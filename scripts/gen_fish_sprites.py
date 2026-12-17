"""Generate FishPetStageSprites.h and FishPetSprites.h from source pixel-art sheets.

Sources live in assets/fishpet/:
  - fish_growth_sheet_source.jpg  (8 species x 5 growth stages x 2 frames)
  - puffer_puffed_source.png      (bloated Pufferfish f0/f1)
  - decor_crew_source.png         (Shrimp f0/f1, Snail f0/f1, Castle, Poop, Chest, ChestOpen)
  - toolbar_icons_source.png      (Feed, Clean, Filter, Med, Heart, Light, Sleep)
  - hardscape_source.png          (DriftwoodArch, DragonStone, SlateCave)
  - plants_tall_source.png        (Vallisneria, Rotala, AmazonSword, Hornwort f0/f1)
  - plants_low_source.png         (Anubias, Crypt, JavaFern f0/f1, JavaMoss, Hairgrass)

Run:
    python3 scripts/gen_fish_sprites.py
    python3 scripts/gen_fish_sprites.py --previews

After regenerating, format headers if needed with `./bin/clang-format-fix -g`.
"""
from __future__ import annotations

import argparse
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage

SPECIES = ["Goldfish", "Guppy", "Betta", "Molly", "Pufferfish", "Catfish", "NeonTetra", "Corydoras"]
STAGES = ["Egg", "Fry", "Juvenile", "Adult", "Elder"]

# Realistic relative target widths (in native 1x e-ink pixels) per species and growth stage.
TARGET_WIDTHS = {
    "Goldfish":   [18, 25, 36, 50, 62],
    "Catfish":    [18, 26, 38, 52, 64],
    "Betta":      [16, 24, 34, 46, 56],
    "Molly":      [16, 22, 32, 44, 52],
    "Pufferfish": [18, 22, 32, 42, 50],
    "Guppy":      [14, 20, 28, 38, 46],
    "Corydoras":  [14, 20, 26, 34, 40],
    "NeonTetra":  [12, 18, 22, 28, 34],
}

# Bloated Pufferfish widths (Egg reuses normal egg; swimming stages expand ~1.25-1.3x).
PUFFER_PUFFED_WIDTHS = [18, 28, 40, 52, 62]

# Reference dimensions of the original 5x16 sheet layout used to locate cells.
REF_W = 1110.0
REF_H = 2922.0


def extract_cell_sprite(sheet_gray: np.ndarray, si: int, gi: int, fr: int) -> np.ndarray:
    """Crop the sprite bitmap from cell (si, gi, fr), excluding the text label above it."""
    H, W = sheet_gray.shape
    sx, sy = W / REF_W, H / REF_H
    row = si * 2 + fr
    x0 = max(0, int((10 + gi * 220 - 6) * sx))
    x1 = min(W, int((10 + gi * 220 + 216) * sx))
    y0 = max(0, int((10 + row * 182) * sy))
    y1 = min(H, int((10 + row * 182 + 180) * sy))
    crop = sheet_gray[y0:y1, x0:x1]
    dark = crop < 180

    lbl, n = ndimage.label(ndimage.binary_dilation(dark, iterations=2))
    best_cid = None
    best_area = 0
    for cid in range(1, n + 1):
        m = (lbl == cid) & dark
        ys, xs = np.where(m)
        if len(ys) == 0:
            continue
        bh = int(ys.max() - ys.min() + 1)
        # Skip thin text labels above the sprite.
        if bh < 12:
            continue
        area = int(len(ys))
        if area > best_area:
            best_area = area
            best_cid = cid

    if best_cid is None:
        raise RuntimeError(f"Failed to locate sprite for {SPECIES[si]} {STAGES[gi]} f{fr}")

    mask = (lbl == best_cid) & dark
    ys, xs = np.where(mask)
    return crop[ys.min():ys.max() + 1, xs.min():xs.max() + 1]


def resample_and_binarize(sub: np.ndarray, nw: int, nh: int, thresh: int = 178) -> np.ndarray:
    """Downsample grayscale crop to (nw, nh) and threshold to a crisp 1-bit boolean mask."""
    im = Image.fromarray(sub)
    # Use BOX for >2x downsampling to avoid Lanczos ringing on sharp pixel edges; BILINEAR otherwise.
    method = Image.Resampling.BOX if (sub.shape[1] / nw >= 2.0) else Image.Resampling.BILINEAR
    small = np.array(im.resize((nw, nh), method))
    out = small < thresh
    return out


def compute_opaque_fill(outline: np.ndarray, close_iters: int = 1) -> np.ndarray:
    """Flood-fill closed interiors so sprites occlude background plants and hardscape."""
    # Close tiny 1-2px outline gaps (e.g. from downsampling) solely for computing the opaque interior mask.
    closed = ndimage.binary_closing(outline, structure=np.ones((3, 3), dtype=bool), iterations=close_iters)
    fill = ndimage.binary_fill_holes(closed) | outline
    return fill


def align_pair_to_canvas(
    out0: np.ndarray,
    fill0: np.ndarray,
    out1: np.ndarray,
    fill1: np.ndarray,
    align_x: str = "right",
    align_y: str = "center",
) -> tuple[np.ndarray, np.ndarray, np.ndarray, np.ndarray]:
    """Pad a 2-frame pair into a shared (W, H) canvas with stable anchor alignment."""
    h0, w0 = out0.shape
    h1, w1 = out1.shape
    W = max(w0, w1)
    H = max(h0, h1)

    def place(arr: np.ndarray, dx: int, dy: int) -> np.ndarray:
        canvas = np.zeros((H, W), dtype=bool)
        h, w = arr.shape
        canvas[dy:dy + h, dx:dx + w] = arr
        return canvas

    def offset_x(w: int) -> int:
        if align_x == "right":
            return W - w
        if align_x == "left":
            return 0
        return (W - w) // 2

    def offset_y(h: int) -> int:
        if align_y == "bottom":
            return H - h
        if align_y == "top":
            return 0
        return (H - h) // 2

    dx0, dy0 = offset_x(w0), offset_y(h0)
    dx1, dy1 = offset_x(w1), offset_y(h1)
    return place(out0, dx0, dy0), place(fill0, dx0, dy0), place(out1, dx1, dy1), place(fill1, dx1, dy1)


def build_fish_sprites(source_path: Path):
    """Extract, scale, binarize, and align all 80 fish sprites."""
    sheet = np.array(Image.open(source_path).convert("L"))
    sprites = {}
    for si, sp in enumerate(SPECIES):
        for gi, st in enumerate(STAGES):
            target_w = TARGET_WIDTHS[sp][gi]
            sub0 = extract_cell_sprite(sheet, si, gi, 0)
            sub1 = extract_cell_sprite(sheet, si, gi, 1)

            scale0 = target_w / sub0.shape[1]
            nw0 = max(1, int(round(sub0.shape[1] * scale0)))
            nh0 = max(1, int(round(sub0.shape[0] * scale0)))

            if gi == 0:
                # Normalize egg f1 width independently to avoid AI generation size drift.
                scale1 = target_w / sub1.shape[1]
            else:
                # Preserve natural fin/tail flare between f0 and f1 by sharing f0's scale.
                scale1 = scale0
            nw1 = max(1, int(round(sub1.shape[1] * scale1)))
            nh1 = max(1, int(round(sub1.shape[0] * scale1)))

            thresh = 172 if gi <= 1 else 164
            out0 = resample_and_binarize(sub0, nw0, nh0, thresh=thresh)
            out1 = resample_and_binarize(sub1, nw1, nh1, thresh=thresh)
            fill0 = compute_opaque_fill(out0)
            fill1 = compute_opaque_fill(out1)

            align_x = "center" if gi == 0 else "right"
            align_y = "center"
            out0, fill0, out1, fill1 = align_pair_to_canvas(out0, fill0, out1, fill1, align_x=align_x, align_y=align_y)
            sprites[(sp, st)] = ((out0, fill0), (out1, fill1))
    return sprites


def extract_grid_cell(gray: np.ndarray, rows: int, cols: int, r: int, c: int) -> np.ndarray:
    H, W = gray.shape
    # Find natural white horizontal split lines near expected row boundaries so off-center rows don't clip.
    row_splits = [0]
    row_has_ink = (gray < 190).any(axis=1)
    for ri in range(1, rows):
        nom = int(round(H * ri / rows))
        lo = max(row_splits[-1] + 10, nom - H // (rows * 3))
        hi = min(H - 10, nom + H // (rows * 3))
        best_y = nom
        best_run = -1
        cur = 0
        for y in range(lo, hi):
            if not row_has_ink[y]:
                cur += 1
                if cur > best_run:
                    best_run = cur
                    best_y = y - cur // 2
            else:
                cur = 0
        row_splits.append(best_y)
    row_splits.append(H)

    cw = W // cols
    cell = gray[row_splits[r]:row_splits[r + 1], c * cw:(c + 1) * cw]
    ys, xs = np.where(cell < 185)
    if len(ys) == 0:
        raise RuntimeError(f"Empty grid cell ({r}, {c})")
    return cell[ys.min():ys.max() + 1, xs.min():xs.max() + 1]


def build_puffer_puffed(puffer_path: Path, fish_sprites):
    """Extract and scale bloated Pufferfish frames for Fry..Elder (Egg reuses normal Egg)."""
    gray = np.array(Image.open(puffer_path).convert("L"))
    src0 = extract_grid_cell(gray, 1, 2, 0, 0)
    src1 = extract_grid_cell(gray, 1, 2, 0, 1)

    puffed = [fish_sprites[("Pufferfish", "Egg")]]
    for gi in range(1, len(STAGES)):
        target_w = PUFFER_PUFFED_WIDTHS[gi]
        sc = target_w / src0.shape[1]
        nw0, nh0 = max(1, int(round(src0.shape[1] * sc))), max(1, int(round(src0.shape[0] * sc)))
        nw1, nh1 = max(1, int(round(src1.shape[1] * sc))), max(1, int(round(src1.shape[0] * sc)))
        thresh = 175 if gi == 1 else 168
        out0 = resample_and_binarize(src0, nw0, nh0, thresh=thresh)
        out1 = resample_and_binarize(src1, nw1, nh1, thresh=thresh)
        fill0 = compute_opaque_fill(out0, close_iters=1)
        fill1 = compute_opaque_fill(out1, close_iters=1)
        out0, fill0, out1, fill1 = align_pair_to_canvas(out0, fill0, out1, fill1, align_x="center", align_y="center")
        puffed.append(((out0, fill0), (out1, fill1)))
    return puffed


def build_scenery_sprites(hardscape_path: Path, tall_path: Path, low_path: Path):
    """Extract, scale, and binarize hardscape and all 9 plant species."""
    hard_gray = np.array(Image.open(hardscape_path).convert("L"))
    tall_gray = np.array(Image.open(tall_path).convert("L"))
    low_gray = np.array(Image.open(low_path).convert("L"))

    def make_w(src: np.ndarray, target_w: int, thresh: int = 170, close_iters: int = 1, bottom_bridge: bool = False):
        sc = target_w / src.shape[1]
        nw, nh = target_w, max(1, int(round(src.shape[0] * sc)))
        out = resample_and_binarize(src, nw, nh, thresh=thresh)
        if bottom_bridge:
            closed = out.copy()
            # Bridge bottom-row stone edges where rocks meet the sand.
            cols = np.where(closed[-2:, :].any(axis=0))[0]
            if len(cols):
                closed[-1, cols.min():cols.max() + 1] = True
            closed = ndimage.binary_closing(closed, structure=np.ones((3, 3), dtype=bool), iterations=close_iters)
            fill = ndimage.binary_fill_holes(closed) | out
        else:
            fill = compute_opaque_fill(out, close_iters=close_iters)
        return out, fill

    def make_h(src: np.ndarray, target_h: int, thresh: int = 170, close_iters: int = 1):
        sc = target_h / src.shape[0]
        nw, nh = max(1, int(round(src.shape[1] * sc))), target_h
        out = resample_and_binarize(src, nw, nh, thresh=thresh)
        fill = compute_opaque_fill(out, close_iters=close_iters)
        return out, fill

    def make_pair_h(src0, src1, target_h: int, thresh: int = 170, align_y: str = "bottom"):
        sc = target_h / src0.shape[0]
        nw0, nh0 = max(1, int(round(src0.shape[1] * sc))), target_h
        nw1, nh1 = max(1, int(round(src1.shape[1] * sc))), max(1, int(round(src1.shape[0] * sc)))
        o0 = resample_and_binarize(src0, nw0, nh0, thresh=thresh)
        o1 = resample_and_binarize(src1, nw1, nh1, thresh=thresh)
        f0 = compute_opaque_fill(o0, close_iters=1)
        f1 = compute_opaque_fill(o1, close_iters=1)
        o0, f0, o1, f1 = align_pair_to_canvas(o0, f0, o1, f1, align_x="center", align_y=align_y)
        return (o0, f0), (o1, f1)

    def make_pair_w(src0, src1, target_w: int, thresh: int = 170, align_y: str = "bottom"):
        sc = target_w / src0.shape[1]
        nw0, nh0 = target_w, max(1, int(round(src0.shape[0] * sc)))
        nw1, nh1 = max(1, int(round(src1.shape[1] * sc))), max(1, int(round(src1.shape[0] * sc)))
        o0 = resample_and_binarize(src0, nw0, nh0, thresh=thresh)
        o1 = resample_and_binarize(src1, nw1, nh1, thresh=thresh)
        f0 = compute_opaque_fill(o0, close_iters=1)
        f1 = compute_opaque_fill(o1, close_iters=1)
        o0, f0, o1, f1 = align_pair_to_canvas(o0, f0, o1, f1, align_x="center", align_y=align_y)
        return (o0, f0), (o1, f1)

    # Hardscape (do NOT bridge bottom of DriftwoodArch so arch opening stays transparent!)
    driftwood = make_w(extract_grid_cell(hard_gray, 2, 2, 0, 0), 138, thresh=170, close_iters=1, bottom_bridge=False)
    dragon_stone = make_w(extract_grid_cell(hard_gray, 2, 2, 0, 1), 72, thresh=168, close_iters=1, bottom_bridge=True)
    slate_cave = make_w(extract_grid_cell(hard_gray, 2, 2, 1, 0), 86, thresh=168, close_iters=1, bottom_bridge=True)

    # Tall swaying plants (4 rows x 2 cols)
    vallisneria = make_pair_h(extract_grid_cell(tall_gray, 4, 2, 0, 0), extract_grid_cell(tall_gray, 4, 2, 0, 1), 128, thresh=174, align_y="bottom")
    rotala = make_pair_h(extract_grid_cell(tall_gray, 4, 2, 1, 0), extract_grid_cell(tall_gray, 4, 2, 1, 1), 86, thresh=176, align_y="bottom")
    amazon_sword = make_pair_h(extract_grid_cell(tall_gray, 4, 2, 2, 0), extract_grid_cell(tall_gray, 4, 2, 2, 1), 126, thresh=172, align_y="bottom")
    hornwort = make_pair_h(extract_grid_cell(tall_gray, 4, 2, 3, 0), extract_grid_cell(tall_gray, 4, 2, 3, 1), 62, thresh=176, align_y="top")

    # Mid/low plants (3 rows x 2 cols)
    anubias = make_w(extract_grid_cell(low_gray, 3, 2, 0, 0), 42, thresh=172, close_iters=1)
    crypt = make_w(extract_grid_cell(low_gray, 3, 2, 0, 1), 48, thresh=172, close_iters=1)
    java_fern = make_pair_w(extract_grid_cell(low_gray, 3, 2, 1, 0), extract_grid_cell(low_gray, 3, 2, 1, 1), 38, thresh=172, align_y="bottom")
    java_moss = make_w(extract_grid_cell(low_gray, 3, 2, 2, 0), 44, thresh=168, close_iters=2, bottom_bridge=True)
    hairgrass = make_w(extract_grid_cell(low_gray, 3, 2, 2, 1), 48, thresh=175, close_iters=1)

    return {
        "single": {
            "DriftwoodArch": driftwood,
            "DragonStone": dragon_stone,
            "SlateCave": slate_cave,
            "PlantAnubias": anubias,
            "PlantCrypt": crypt,
            "PlantJavaMoss": java_moss,
            "PlantHairgrass": hairgrass,
        },
        "sway": {
            "PlantVallisneria": vallisneria,
            "PlantRotala": rotala,
            "PlantAmazonSword": amazon_sword,
            "PlantHornwort": hornwort,
            "PlantJavaFern": java_fern,
        },
    }


def build_decor_and_icons(decor_path: Path, toolbar_path: Path):
    """Extract, scale, and binarize decor, crew, and toolbar icons."""
    decor_gray = np.array(Image.open(decor_path).convert("L"))
    toolbar_gray = np.array(Image.open(toolbar_path).convert("L"))

    # Crew & decor layout: 4 rows x 2 cols
    shrimp0_src = extract_grid_cell(decor_gray, 4, 2, 0, 0)
    shrimp1_src = extract_grid_cell(decor_gray, 4, 2, 0, 1)
    snail0_src = extract_grid_cell(decor_gray, 4, 2, 1, 0)
    snail1_src = extract_grid_cell(decor_gray, 4, 2, 1, 1)
    castle_src = extract_grid_cell(decor_gray, 4, 2, 2, 0)
    poop_src = extract_grid_cell(decor_gray, 4, 2, 2, 1)
    chest_src = extract_grid_cell(decor_gray, 4, 2, 3, 0)
    chest_open_src = extract_grid_cell(decor_gray, 4, 2, 3, 1)

    def scale_by_w(src: np.ndarray, target_w: int, thresh: int = 175, close_iters: int = 1) -> tuple[np.ndarray, np.ndarray]:
        sc = target_w / src.shape[1]
        nw = target_w
        nh = max(1, int(round(src.shape[0] * sc)))
        out = resample_and_binarize(src, nw, nh, thresh=thresh)
        fill = compute_opaque_fill(out, close_iters=close_iters)
        return out, fill

    def scale_by_h(src: np.ndarray, target_h: int, thresh: int = 175, close_iters: int = 1) -> tuple[np.ndarray, np.ndarray]:
        sc = target_h / src.shape[0]
        nw = max(1, int(round(src.shape[1] * sc)))
        nh = target_h
        out = resample_and_binarize(src, nw, nh, thresh=thresh)
        fill = compute_opaque_fill(out, close_iters=close_iters)
        return out, fill

    # Shrimp f0/f1 (~30px wide)
    sh0_o, sh0_f = scale_by_w(shrimp0_src, 30, thresh=176)
    sh1_o, sh1_f = scale_by_w(shrimp1_src, 30, thresh=176)
    sh0_o, sh0_f, sh1_o, sh1_f = align_pair_to_canvas(sh0_o, sh0_f, sh1_o, sh1_f, align_x="right", align_y="bottom")

    # Snail f0/f1 (~24px wide); use higher threshold for fill contour so faint mouth pixels close the body.
    sn0_o, _ = scale_by_w(snail0_src, 24, thresh=180, close_iters=2)
    _, sn0_f = scale_by_w(snail0_src, 24, thresh=215, close_iters=2)
    sn0_f |= sn0_o
    sn1_o, _ = scale_by_w(snail1_src, 25, thresh=180, close_iters=2)
    _, sn1_f = scale_by_w(snail1_src, 25, thresh=215, close_iters=2)
    sn1_f |= sn1_o
    sn0_o, sn0_f, sn1_o, sn1_f = align_pair_to_canvas(sn0_o, sn0_f, sn1_o, sn1_f, align_x="right", align_y="bottom")

    # Castle (~56px tall); close bottom wall brick gaps so plants don't bleed through stone walls.
    castle_o, castle_f = scale_by_h(castle_src, 56, thresh=172, close_iters=2)
    # Also bridge the bottom-most row across the castle's base footprint for opaque stone fill.
    castle_closed = castle_o.copy()
    castle_closed[-1, :] = True
    castle_closed = ndimage.binary_closing(castle_closed, structure=np.ones((3, 3), dtype=bool), iterations=2)
    castle_f = ndimage.binary_fill_holes(castle_closed) | castle_o
    castle_f[-1, :] = castle_o[-1, :] | (ndimage.binary_erosion(castle_f[-2:, :], structure=np.ones((2, 1)))[-1, :] if castle_o.shape[0] >= 2 else castle_o[-1, :])

    # Poop (~16px wide)
    poop_o, poop_f = scale_by_w(poop_src, 16, thresh=175)

    # Chest closed & open share the same scale factor so the box width stays identical.
    chest_scale = 34.0 / chest_src.shape[1]
    chest_o = resample_and_binarize(chest_src, 34, max(1, int(round(chest_src.shape[0] * chest_scale))), thresh=172)
    chest_f = compute_opaque_fill(chest_o, close_iters=2)
    chest_open_o = resample_and_binarize(
        chest_open_src,
        max(1, int(round(chest_open_src.shape[1] * chest_scale))),
        max(1, int(round(chest_open_src.shape[0] * chest_scale))),
        thresh=172,
    )
    chest_open_f = compute_opaque_fill(chest_open_o, close_iters=2)

    # Toolbar icons: 2 rows x 4 cols, fit centered into 28x28 canvas
    icon_names = ["Feed", "Clean", "Filter", "Med", "Heart", "Light", "Sleep"]
    icons = {}
    for idx, name in enumerate(icon_names):
        r, c = divmod(idx, 4)
        src = extract_grid_cell(toolbar_gray, 2, 4, r, c)
        sh, sw = src.shape
        max_dim = 26
        sc = min(max_dim / sw, max_dim / sh)
        nw = max(1, int(round(sw * sc)))
        nh = max(1, int(round(sh * sc)))
        # Toolbar icons need crisp high-contrast edges for white-on-black inversion.
        small = np.array(Image.fromarray(src).resize((nw, nh), Image.Resampling.BOX))
        mask = small < 175
        canvas = np.zeros((28, 28), dtype=bool)
        ox = (28 - nw) // 2
        oy = (28 - nh) // 2
        canvas[oy:oy + nh, ox:ox + nw] = mask
        icons[name] = canvas

    # Compact floating heart for above-fish happy indicator (18x16)
    heart_src = extract_grid_cell(toolbar_gray, 2, 4, 1, 0)
    sc_h = min(18 / heart_src.shape[1], 16 / heart_src.shape[0])
    hnw = max(1, int(round(heart_src.shape[1] * sc_h)))
    hnh = max(1, int(round(heart_src.shape[0] * sc_h)))
    icons["FloatingHeart"] = np.array(Image.fromarray(heart_src).resize((hnw, hnh), Image.Resampling.BOX)) < 175

    decor = {
        "Shrimp": ((sh0_o, sh0_f), (sh1_o, sh1_f)),
        "Snail": ((sn0_o, sn0_f), (sn1_o, sn1_f)),
        "Castle": (castle_o, castle_f),
        "Poop": (poop_o, poop_f),
        "Chest": (chest_o, chest_f),
        "ChestOpen": (chest_open_o, chest_open_f),
    }
    return decor, icons


def pack_mask_bytes(mask: np.ndarray) -> list[int]:
    """Pack a boolean (H, W) mask MSB-first into byte rows (stride = (W + 7) // 8)."""
    h, w = mask.shape
    stride = (w + 7) // 8
    out: list[int] = []
    for y in range(h):
        for bx in range(stride):
            byte = 0
            for bit in range(8):
                x = bx * 8 + bit
                if x < w and mask[y, x]:
                    byte |= 1 << (7 - bit)
            out.append(byte)
    return out


def format_byte_array(name: str, data: list[int]) -> str:
    lines = [f"inline constexpr uint8_t {name}[{len(data)}] = {{\n"]
    for i in range(0, len(data), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in data[i:i + 16])
        comma = "," if i + 16 < len(data) else ""
        lines.append(f"    {chunk}{comma}\n")
    lines.append("};\n")
    return "".join(lines)


def generate_stage_header(sprites, puffer_puffed) -> str:
    out = [
        "#pragma once\n",
        "// Generated by scripts/gen_fish_sprites.py. Do not edit by hand.\n",
        "// 1-bit byte-packed stage sprites: 8 species x 5 growth stages x 2 animation frames,\n",
        "// plus bloated Pufferfish frames.\n",
        "#include <GfxRenderer.h>\n\n",
        "#include <cstdint>\n\n",
        "namespace fishart {\n\n",
        "inline constexpr int kStageSpeciesCount = 8;\n",
        "inline constexpr int kStageGrowthCount = 5;\n",
        "inline constexpr int kStageFrameCount = 2;\n\n",
        "struct StageSprite {\n",
        "  const uint8_t* outline;\n",
        "  const uint8_t* fill;\n",
        "  uint8_t width;\n",
        "  uint8_t height;\n",
        "};\n\n",
    ]

    for sp in SPECIES:
        for st in STAGES:
            for fr in (0, 1):
                outline, fill = sprites[(sp, st)][fr]
                out.append(format_byte_array(f"k{sp}{st}Out{fr}", pack_mask_bytes(outline)))
                out.append(format_byte_array(f"k{sp}{st}Fill{fr}", pack_mask_bytes(fill)))
            out.append("\n")

    for gi in range(1, len(STAGES)):
        st = STAGES[gi]
        for fr in (0, 1):
            outline, fill = puffer_puffed[gi][fr]
            out.append(format_byte_array(f"kPufferfishPuffed{st}Out{fr}", pack_mask_bytes(outline)))
            out.append(format_byte_array(f"kPufferfishPuffed{st}Fill{fr}", pack_mask_bytes(fill)))
        out.append("\n")

    out.append(
        "inline constexpr StageSprite kStageSprites[kStageSpeciesCount][kStageGrowthCount][kStageFrameCount] = {\n"
    )
    for si, sp in enumerate(SPECIES):
        out.append(f"    {{// {sp}\n")
        for gi, st in enumerate(STAGES):
            h, w = sprites[(sp, st)][0][0].shape
            out.append(f"     {{// {st}\n")
            for fr in (0, 1):
                comma = "," if fr == 0 else ""
                out.append(f"      {{k{sp}{st}Out{fr}, k{sp}{st}Fill{fr}, {w}, {h}}}{comma}\n")
            out.append("     },\n" if gi != len(STAGES) - 1 else "     }\n")
        out.append("    },\n" if si != len(SPECIES) - 1 else "    }\n")
    out.append("};\n\n")

    out.append("inline constexpr StageSprite kPufferPuffedSprites[kStageGrowthCount][kStageFrameCount] = {\n")
    for gi, st in enumerate(STAGES):
        h, w = puffer_puffed[gi][0][0].shape
        out.append(f"    {{// {st}\n")
        for fr in (0, 1):
            comma = "," if fr == 0 else ""
            if gi == 0:
                out.append(f"     {{kPufferfishEggOut{fr}, kPufferfishEggFill{fr}, {w}, {h}}}{comma}\n")
            else:
                out.append(f"     {{kPufferfishPuffed{st}Out{fr}, kPufferfishPuffed{st}Fill{fr}, {w}, {h}}}{comma}\n")
        out.append("    },\n" if gi != len(STAGES) - 1 else "    }\n")
    out.append("};\n\n")

    out.append("inline constexpr int kStageDisplayWidth[kStageSpeciesCount][kStageGrowthCount] = {\n")
    for sp in SPECIES:
        dims = [str(sprites[(sp, st)][0][0].shape[1]) for st in STAGES]
        out.append("    {" + ", ".join(dims) + "},\n")
    out.append("};\n")

    out.append("inline constexpr int kStageDisplayHeight[kStageSpeciesCount][kStageGrowthCount] = {\n")
    for sp in SPECIES:
        dims = [str(sprites[(sp, st)][0][0].shape[0]) for st in STAGES]
        out.append("    {" + ", ".join(dims) + "},\n")
    out.append("};\n\n")

    out.append("""inline int stageDisplayWidth(uint8_t species, uint8_t growth) {
  if (species >= kStageSpeciesCount) species = 0;
  return kStageDisplayWidth[species][(growth < kStageGrowthCount) ? growth : 0];
}
inline int stageDisplayHeight(uint8_t species, uint8_t growth) {
  if (species >= kStageSpeciesCount) species = 0;
  return kStageDisplayHeight[species][(growth < kStageGrowthCount) ? growth : 0];
}

inline const StageSprite& stageSprite(uint8_t species, uint8_t growth, uint8_t frame) {
  if (species >= kStageSpeciesCount) species = 0;
  if (growth >= kStageGrowthCount) growth = 0;
  return kStageSprites[species][growth][frame & 1u];
}

#ifndef FISHART_DRAW_PACKED_MASK_RUNS_DEFINED
#define FISHART_DRAW_PACKED_MASK_RUNS_DEFINED
// Draw a 1-bit MSB-first packed mask using horizontal runs: far fewer fillRect calls
// than per-pixel drawing, which matters on the no-PSRAM C3.
inline void drawPackedMaskRuns(GfxRenderer& r, const uint8_t* data, int w, int h, int x, int y, int scale, bool flipX,
                               bool fg) {
  const int stride = (w + 7) / 8;
  for (int row = 0; row < h; ++row) {
    const uint8_t* rowPtr = data + row * stride;
    int runStart = -1;
    for (int col = 0; col <= w; ++col) {
      bool on = false;
      if (col < w) {
        const int srcCol = flipX ? (w - 1 - col) : col;
        on = ((rowPtr[srcCol >> 3] >> (7 - (srcCol & 7))) & 1u) != 0;
      }
      if (on) {
        if (runStart < 0) runStart = col;
      } else if (runStart >= 0) {
        r.fillRect(x + runStart * scale, y + row * scale, (col - runStart) * scale, scale, fg);
        runStart = -1;
      }
    }
  }
}
#endif

inline void drawStageSprite(GfxRenderer& r, uint8_t species, uint8_t growth, uint8_t frame, int x, int y, int scale,
                            bool flipX = false) {
  const StageSprite& sprite = stageSprite(species, growth, frame);
  drawPackedMaskRuns(r, sprite.fill, sprite.width, sprite.height, x, y, scale, flipX, false);
  drawPackedMaskRuns(r, sprite.outline, sprite.width, sprite.height, x, y, scale, flipX, true);
}

inline const StageSprite& pufferPuffedSprite(uint8_t growth, uint8_t frame) {
  if (growth >= kStageGrowthCount) growth = 0;
  return kPufferPuffedSprites[growth][frame & 1u];
}

inline void drawPufferPuffedSprite(GfxRenderer& r, uint8_t growth, uint8_t frame, int normalX, int normalY, int scale,
                                   bool flipX = false) {
  const StageSprite& normal = stageSprite(4, growth, frame);
  const StageSprite& puffed = pufferPuffedSprite(growth, frame);
  const int px = normalX + (static_cast<int>(normal.width) - static_cast<int>(puffed.width)) * scale / 2;
  const int py = normalY + (static_cast<int>(normal.height) - static_cast<int>(puffed.height)) * scale / 2;
  drawPackedMaskRuns(r, puffed.fill, puffed.width, puffed.height, px, py, scale, flipX, false);
  drawPackedMaskRuns(r, puffed.outline, puffed.width, puffed.height, px, py, scale, flipX, true);
}

}  // namespace fishart
""")
    return "".join(out)


def generate_sprites_header(decor, icons) -> str:
    out = [
        "#pragma once\n",
        "// Generated by scripts/gen_fish_sprites.py. Do not edit by hand.\n",
        "// 1-bit byte-packed aquarium decor, algae crew, and toolbar icons.\n",
        "#include <GfxRenderer.h>\n\n",
        "#include <cstdint>\n\n",
        "namespace fishart {\n\n",
        "struct PackedSprite {\n",
        "  const uint8_t* mask;\n",
        "  uint8_t width;\n",
        "  uint8_t height;\n",
        "};\n\n",
        "#ifndef FISHART_OUTLINED_PACKED_SPRITE_DEFINED\n",
        "#define FISHART_OUTLINED_PACKED_SPRITE_DEFINED\n",
        "struct OutlinedPackedSprite {\n",
        "  const uint8_t* outline;\n",
        "  const uint8_t* fill;\n",
        "  uint8_t width;\n",
        "  uint8_t height;\n",
        "};\n",
        "#endif\n\n",
        "#ifndef FISHART_DRAW_PACKED_MASK_RUNS_DEFINED\n",
        "#define FISHART_DRAW_PACKED_MASK_RUNS_DEFINED\n",
        "inline void drawPackedMaskRuns(GfxRenderer& r, const uint8_t* data, int w, int h, int x, int y, int scale, bool flipX,\n",
        "                               bool fg) {\n",
        "  const int stride = (w + 7) / 8;\n",
        "  for (int row = 0; row < h; ++row) {\n",
        "    const uint8_t* rowPtr = data + row * stride;\n",
        "    int runStart = -1;\n",
        "    for (int col = 0; col <= w; ++col) {\n",
        "      bool on = false;\n",
        "      if (col < w) {\n",
        "        const int srcCol = flipX ? (w - 1 - col) : col;\n",
        "        on = ((rowPtr[srcCol >> 3] >> (7 - (srcCol & 7))) & 1u) != 0;\n",
        "      }\n",
        "      if (on) {\n",
        "        if (runStart < 0) runStart = col;\n",
        "      } else if (runStart >= 0) {\n",
        "        r.fillRect(x + runStart * scale, y + row * scale, (col - runStart) * scale, scale, fg);\n",
        "        runStart = -1;\n",
        "      }\n",
        "    }\n",
        "  }\n",
        "}\n",
        "#endif\n\n",
        "inline void drawPackedSprite(GfxRenderer& r, const PackedSprite& sprite, int x, int y, int scale = 1,\n",
        "                             bool flipX = false, bool fg = true) {\n",
        "  drawPackedMaskRuns(r, sprite.mask, sprite.width, sprite.height, x, y, scale, flipX, fg);\n",
        "}\n\n",
        "#ifndef FISHART_DRAW_OUTLINED_PACKED_SPRITE_DEFINED\n",
        "#define FISHART_DRAW_OUTLINED_PACKED_SPRITE_DEFINED\n",
        "inline void drawOutlinedPackedSprite(GfxRenderer& r, const OutlinedPackedSprite& sprite, int x, int y, int scale = 1,\n",
        "                                     bool flipX = false) {\n",
        "  drawPackedMaskRuns(r, sprite.fill, sprite.width, sprite.height, x, y, scale, flipX, false);\n",
        "  drawPackedMaskRuns(r, sprite.outline, sprite.width, sprite.height, x, y, scale, flipX, true);\n",
        "}\n",
        "#endif\n\n",
        "// ---- Toolbar Icons & Floating Heart -------------------------------------\n",
    ]

    for name in ["Feed", "Clean", "Filter", "Med", "Heart", "Light", "Sleep", "FloatingHeart"]:
        mask = icons[name]
        h, w = mask.shape
        out.append(format_byte_array(f"kIcon{name}Bits", pack_mask_bytes(mask)))
        out.append(f"inline constexpr PackedSprite kIcon{name} = {{kIcon{name}Bits, {w}, {h}}};\n\n")

    out.append("// ---- Algae Crew (2 frames each, outlined with opaque white fill) --------\n")
    for crew_name in ("Shrimp", "Snail"):
        for fr in (0, 1):
            outline, fill = decor[crew_name][fr]
            out.append(format_byte_array(f"k{crew_name}Out{fr}", pack_mask_bytes(outline)))
            out.append(format_byte_array(f"k{crew_name}Fill{fr}", pack_mask_bytes(fill)))
        h, w = decor[crew_name][0][0].shape
        out.append(f"inline constexpr OutlinedPackedSprite k{crew_name}[2] = {{\n")
        out.append(f"    {{k{crew_name}Out0, k{crew_name}Fill0, {w}, {h}}},\n")
        out.append(f"    {{k{crew_name}Out1, k{crew_name}Fill1, {w}, {h}}},\n")
        out.append("};\n\n")

    out.append("// ---- Aquarium Decor & Waste --------------------------------------------\n")
    for decor_name in ("Castle", "Chest", "ChestOpen", "Poop"):
        outline, fill = decor[decor_name]
        h, w = outline.shape
        out.append(format_byte_array(f"k{decor_name}Out", pack_mask_bytes(outline)))
        out.append(format_byte_array(f"k{decor_name}Fill", pack_mask_bytes(fill)))
        out.append(f"inline constexpr OutlinedPackedSprite k{decor_name} = {{k{decor_name}Out, k{decor_name}Fill, {w}, {h}}};\n\n")

    out.append("}  // namespace fishart\n")
    return "".join(out)


def render_fish_preview(sprites, outpath: Path):
    scale = 3
    max_w = max(sprites[(sp, st)][0][0].shape[1] for sp in SPECIES for st in STAGES)
    max_h = max(sprites[(sp, st)][0][0].shape[0] for sp in SPECIES for st in STAGES)
    cellw = max_w * scale + 16
    cellh = max_h * scale + 12
    cols = len(STAGES)
    rows = len(SPECIES) * 2
    labelh = 16
    pad = 10
    W = pad + cols * (cellw + pad)
    H = pad + rows * (cellh + labelh + pad)
    img = Image.new("RGB", (W, H), "white")
    dr = ImageDraw.Draw(img)
    for si, sp in enumerate(SPECIES):
        for fr in (0, 1):
            row = si * 2 + fr
            for gi, st in enumerate(STAGES):
                outline, fill = sprites[(sp, st)][fr]
                h, w = outline.shape
                x0 = pad + gi * (cellw + pad) + (cellw - w * scale) // 2
                y0 = pad + row * (cellh + labelh + pad) + labelh + (cellh - h * scale) // 2
                # Draw fill slightly off-white so opaque mask is visible in preview, then black outline.
                for y in range(h):
                    for x in range(w):
                        if fill[y, x]:
                            dr.rectangle(
                                [x0 + x * scale, y0 + y * scale, x0 + (x + 1) * scale - 1, y0 + (y + 1) * scale - 1],
                                fill=(235, 240, 245),
                            )
                for y in range(h):
                    for x in range(w):
                        if outline[y, x]:
                            dr.rectangle(
                                [x0 + x * scale, y0 + y * scale, x0 + (x + 1) * scale - 1, y0 + (y + 1) * scale - 1],
                                fill=(0, 0, 0),
                            )
                dr.text(
                    (pad + gi * (cellw + pad) + 4, pad + row * (cellh + labelh + pad) + 1),
                    f"{sp} {st} f{fr} ({w}x{h})",
                    fill=(0, 0, 0),
                )
    outpath.parent.mkdir(parents=True, exist_ok=True)
    img.save(outpath)


def render_decor_icons_preview(decor, icons, outpath: Path):
    scale = 3
    W = 920
    H = 720
    img = Image.new("RGB", (W, H), "white")
    dr = ImageDraw.Draw(img)

    def blit_outlined(outline, fill, x0, y0, label):
        h, w = outline.shape
        dr.text((x0, y0 - 16), f"{label} ({w}x{h})", fill=(0, 0, 0))
        # Checkerboard behind sprite to prove fill mask is opaque.
        for cy in range(0, h * scale, 6):
            for cx in range(0, w * scale, 6):
                if ((cx // 6 + cy // 6) & 1) == 0:
                    dr.rectangle([x0 + cx, y0 + cy, min(x0 + w * scale - 1, x0 + cx + 5), min(y0 + h * scale - 1, y0 + cy + 5)], fill=(220, 220, 220))
        for y in range(h):
            for x in range(w):
                if fill[y, x]:
                    dr.rectangle([x0 + x * scale, y0 + y * scale, x0 + (x + 1) * scale - 1, y0 + (y + 1) * scale - 1], fill=(255, 255, 255))
        for y in range(h):
            for x in range(w):
                if outline[y, x]:
                    dr.rectangle([x0 + x * scale, y0 + y * scale, x0 + (x + 1) * scale - 1, y0 + (y + 1) * scale - 1], fill=(0, 0, 0))

    # Row 1: Crew f0/f1
    blit_outlined(*decor["Shrimp"][0], 20, 34, "Shrimp f0")
    blit_outlined(*decor["Shrimp"][1], 160, 34, "Shrimp f1")
    blit_outlined(*decor["Snail"][0], 300, 34, "Snail f0")
    blit_outlined(*decor["Snail"][1], 440, 34, "Snail f1")
    blit_outlined(*decor["Poop"], 580, 34, "Poop")

    # Row 2: Decor
    blit_outlined(*decor["Castle"], 20, 150, "Castle")
    blit_outlined(*decor["Chest"], 280, 150, "Chest")
    blit_outlined(*decor["ChestOpen"], 440, 150, "ChestOpen")

    # Row 3 & 4: Toolbar Icons (normal + inverted)
    icon_names = ["Feed", "Clean", "Filter", "Med", "Heart", "Light", "Sleep", "FloatingHeart"]
    for i, name in enumerate(icon_names):
        mask = icons[name]
        h, w = mask.shape
        x0 = 20 + i * 110
        y0 = 380
        dr.text((x0, y0 - 16), f"{name} ({w}x{h})", fill=(0, 0, 0))
        dr.rectangle([x0 - 4, y0 - 4, x0 + w * scale + 3, y0 + h * scale + 3], outline=(180, 180, 180))
        for y in range(h):
            for x in range(w):
                if mask[y, x]:
                    dr.rectangle([x0 + x * scale, y0 + y * scale, x0 + (x + 1) * scale - 1, y0 + (y + 1) * scale - 1], fill=(0, 0, 0))

        # Inverted preview (selected toolbar button look)
        iy0 = 510
        dr.rectangle([x0 - 8, iy0 - 8, x0 + w * scale + 7, iy0 + h * scale + 7], fill=(0, 0, 0))
        for y in range(h):
            for x in range(w):
                if mask[y, x]:
                    dr.rectangle([x0 + x * scale, iy0 + y * scale, x0 + (x + 1) * scale - 1, iy0 + (y + 1) * scale - 1], fill=(255, 255, 255))

    outpath.parent.mkdir(parents=True, exist_ok=True)
    img.save(outpath)


def generate_scenery_header(scenery) -> str:
    out = [
        "#pragma once\n",
        "// Generated by scripts/gen_fish_sprites.py. Do not edit by hand.\n",
        "// 1-bit byte-packed aquarium hardscape and plant sprites.\n",
        "#include <GfxRenderer.h>\n\n",
        "#include <cstdint>\n\n",
        "namespace fishart {\n\n",
        "#ifndef FISHART_OUTLINED_PACKED_SPRITE_DEFINED\n",
        "#define FISHART_OUTLINED_PACKED_SPRITE_DEFINED\n",
        "struct OutlinedPackedSprite {\n",
        "  const uint8_t* outline;\n",
        "  const uint8_t* fill;\n",
        "  uint8_t width;\n",
        "  uint8_t height;\n",
        "};\n",
        "#endif\n\n",
        "#ifndef FISHART_DRAW_PACKED_MASK_RUNS_DEFINED\n",
        "#define FISHART_DRAW_PACKED_MASK_RUNS_DEFINED\n",
        "inline void drawPackedMaskRuns(GfxRenderer& r, const uint8_t* data, int w, int h, int x, int y, int scale, bool flipX,\n",
        "                               bool fg) {\n",
        "  const int stride = (w + 7) / 8;\n",
        "  for (int row = 0; row < h; ++row) {\n",
        "    const uint8_t* rowPtr = data + row * stride;\n",
        "    int runStart = -1;\n",
        "    for (int col = 0; col <= w; ++col) {\n",
        "      bool on = false;\n",
        "      if (col < w) {\n",
        "        const int srcCol = flipX ? (w - 1 - col) : col;\n",
        "        on = ((rowPtr[srcCol >> 3] >> (7 - (srcCol & 7))) & 1u) != 0;\n",
        "      }\n",
        "      if (on) {\n",
        "        if (runStart < 0) runStart = col;\n",
        "      } else if (runStart >= 0) {\n",
        "        r.fillRect(x + runStart * scale, y + row * scale, (col - runStart) * scale, scale, fg);\n",
        "        runStart = -1;\n",
        "      }\n",
        "    }\n",
        "  }\n",
        "}\n",
        "#endif\n\n",
        "#ifndef FISHART_DRAW_OUTLINED_PACKED_SPRITE_DEFINED\n",
        "#define FISHART_DRAW_OUTLINED_PACKED_SPRITE_DEFINED\n",
        "inline void drawOutlinedPackedSprite(GfxRenderer& r, const OutlinedPackedSprite& sprite, int x, int y, int scale = 1,\n",
        "                                     bool flipX = false) {\n",
        "  drawPackedMaskRuns(r, sprite.fill, sprite.width, sprite.height, x, y, scale, flipX, false);\n",
        "  drawPackedMaskRuns(r, sprite.outline, sprite.width, sprite.height, x, y, scale, flipX, true);\n",
        "}\n",
        "#endif\n\n",
    ]

    for name, (outline, fill) in scenery["single"].items():
        h, w = outline.shape
        out.append(format_byte_array(f"k{name}Out", pack_mask_bytes(outline)))
        out.append(format_byte_array(f"k{name}Fill", pack_mask_bytes(fill)))
        out.append(f"inline constexpr OutlinedPackedSprite k{name} = {{k{name}Out, k{name}Fill, {w}, {h}}};\n\n")

    for name, pair in scenery["sway"].items():
        for fr in (0, 1):
            outline, fill = pair[fr]
            out.append(format_byte_array(f"k{name}Out{fr}", pack_mask_bytes(outline)))
            out.append(format_byte_array(f"k{name}Fill{fr}", pack_mask_bytes(fill)))
        h, w = pair[0][0].shape
        out.append(f"inline constexpr OutlinedPackedSprite k{name}[2] = {{\n")
        out.append(f"    {{k{name}Out0, k{name}Fill0, {w}, {h}}},\n")
        out.append(f"    {{k{name}Out1, k{name}Fill1, {w}, {h}}},\n")
        out.append("};\n\n")

    out.append("}  // namespace fishart\n")
    return "".join(out)


def render_scenery_puffer_preview(scenery, puffer_puffed, outpath: Path):
    scale = 2
    W = 1360
    H = 980
    img = Image.new("RGB", (W, H), "white")
    dr = ImageDraw.Draw(img)

    def blit_outlined(outline, fill, x0, y0, label):
        h, w = outline.shape
        dr.text((x0, y0 - 15), f"{label} ({w}x{h})", fill=(0, 0, 0))
        for cy in range(0, h * scale, 6):
            for cx in range(0, w * scale, 6):
                if ((cx // 6 + cy // 6) & 1) == 0:
                    dr.rectangle(
                        [x0 + cx, y0 + cy, min(x0 + w * scale - 1, x0 + cx + 5), min(y0 + h * scale - 1, y0 + cy + 5)],
                        fill=(225, 225, 225),
                    )
        for y in range(h):
            for x in range(w):
                if fill[y, x]:
                    dr.rectangle([x0 + x * scale, y0 + y * scale, x0 + (x + 1) * scale - 1, y0 + (y + 1) * scale - 1], fill=(255, 255, 255))
        for y in range(h):
            for x in range(w):
                if outline[y, x]:
                    dr.rectangle([x0 + x * scale, y0 + y * scale, x0 + (x + 1) * scale - 1, y0 + (y + 1) * scale - 1], fill=(0, 0, 0))

    # Row 1: Hardscape + Hornwort
    blit_outlined(*scenery["single"]["DriftwoodArch"], 20, 30, "DriftwoodArch")
    blit_outlined(*scenery["single"]["DragonStone"], 340, 30, "DragonStone")
    blit_outlined(*scenery["single"]["SlateCave"], 540, 30, "SlateCave")
    hx = 760
    for fr in (0, 1):
        o, f = scenery["sway"]["PlantHornwort"][fr]
        blit_outlined(o, f, hx, 30, f"Hornwort f{fr}")
        hx += o.shape[1] * scale + 24

    # Row 2: Tall Plants (f0/f1)
    x = 20
    for name in ("PlantVallisneria", "PlantRotala", "PlantAmazonSword"):
        for fr in (0, 1):
            o, f = scenery["sway"][name][fr]
            blit_outlined(o, f, x, 300, f"{name[5:]} f{fr}")
            x += o.shape[1] * scale + 24

    # Row 3: Low Plants
    x = 20
    for name in ("PlantAnubias", "PlantCrypt", "PlantJavaMoss", "PlantHairgrass"):
        o, f = scenery["single"][name]
        blit_outlined(o, f, x, 600, name[5:])
        x += o.shape[1] * scale + 28
    for fr in (0, 1):
        o, f = scenery["sway"]["PlantJavaFern"][fr]
        blit_outlined(o, f, x, 600, f"JavaFern f{fr}")
        x += o.shape[1] * scale + 24

    # Row 4: Bloated Pufferfish stages
    x = 20
    for gi in range(1, len(STAGES)):
        st = STAGES[gi]
        for fr in (0, 1):
            o, f = puffer_puffed[gi][fr]
            blit_outlined(o, f, x, 750, f"Puffed {st} f{fr}")
            x += max(o.shape[1] * scale + 20, 115)

    outpath.parent.mkdir(parents=True, exist_ok=True)
    img.save(outpath)


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="Generate FishPetStageSprites.h, FishPetSprites.h, and FishPetScenerySprites.h")
    parser.add_argument("--previews", action="store_true", help="Also write preview sheets to docs/screenshots/")
    args = parser.parse_args()

    assets = root / "assets" / "fishpet"
    fish_src = assets / "fish_growth_sheet_source.jpg"
    puffer_src = assets / "puffer_puffed_source.png"
    decor_src = assets / "decor_crew_source.png"
    toolbar_src = assets / "toolbar_icons_source.png"
    hard_src = assets / "hardscape_source.png"
    tall_src = assets / "plants_tall_source.png"
    low_src = assets / "plants_low_source.png"

    sprites = build_fish_sprites(fish_src)
    puffer_puffed = build_puffer_puffed(puffer_src, sprites)
    decor, icons = build_decor_and_icons(decor_src, toolbar_src)
    scenery = build_scenery_sprites(hard_src, tall_src, low_src)

    stage_hdr = root / "src" / "activities" / "plugins" / "FishPetStageSprites.h"
    sprites_hdr = root / "src" / "activities" / "plugins" / "FishPetSprites.h"
    scenery_hdr = root / "src" / "activities" / "plugins" / "FishPetScenerySprites.h"
    stage_hdr.write_text(generate_stage_header(sprites, puffer_puffed))
    sprites_hdr.write_text(generate_sprites_header(decor, icons))
    scenery_hdr.write_text(generate_scenery_header(scenery))

    if args.previews:
        render_fish_preview(sprites, root / "docs" / "screenshots" / "fishpet_growth_stages.png")
        render_decor_icons_preview(decor, icons, root / "docs" / "screenshots" / "fishpet_decor_icons.png")
        render_scenery_puffer_preview(scenery, puffer_puffed, root / "docs" / "screenshots" / "fishpet_scenery_puffer.png")

    print(f"Generated {stage_hdr}, {sprites_hdr}, and {scenery_hdr}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
