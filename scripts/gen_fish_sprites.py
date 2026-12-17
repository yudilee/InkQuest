"""Generate FishPetStageSprites.h (8 species x 5 growth stages x 2 frames).

Run with an optional preview path:
    python3 scripts/gen_fish_sprites.py src/activities/plugins/FishPetStageSprites.h /tmp/fishpet.png

NeonTetra and Corydoras use smaller species-specific stage grids; all other
species share the standard community grid. The checked-in header is
clang-format formatted; after regenerating run `./bin/clang-format-fix -g` (or
format the header with clang-format 21).
"""
from pathlib import Path

from PIL import Image, ImageDraw
import numpy as np

SPECIES = ["Goldfish","Guppy","Betta","Molly","Pufferfish","Catfish","NeonTetra","Corydoras"]
STAGES = [("Egg",12,16),("Fry",12,8),("Juvenile",16,12),("Adult",24,18),("Elder",28,20)]
STAGE_OVERRIDES = {
    # Schooling fish are deliberately smaller than the community fish, with
    # their own grids rather than sharing the Pufferfish/Catfish footprint.
    "NeonTetra": [(8, 10), (10, 6), (14, 8), (18, 10), (20, 12)],
    "Corydoras": [(9, 12), (11, 7), (16, 9), (22, 12), (24, 14)],
}

def stage_dims(species, gi):
    st, w, h = STAGES[gi]
    if species in STAGE_OVERRIDES:
        w, h = STAGE_OVERRIDES[species][gi]
    return st, w, h

def ellipse_bbox(cx,cy,rx,ry):
    return [int(round(cx-rx)), int(round(cy-ry)), int(round(cx+rx)), int(round(cy+ry))]

def sf(v):  # float to int
    return int(round(v))

def silhouette(species, stage_idx, frame, w, h):
    im = Image.new('L',(w,h),0)
    d = ImageDraw.Draw(im)
    if stage_idx == 0:  # egg
        shift = 1 if frame == 1 and w >= 12 else 0
        cx = w/2 - 0.5 + shift
        cy = h/2 - 0.5
        rx = w*0.35
        ry = h*0.40
        d.ellipse(ellipse_bbox(cx,cy,rx,ry), fill=255)
        return im, (cx,cy,rx,ry,None,None)
    # fish geometry
    if species == "Goldfish":
        cx,cy,rx,ry = w*0.61, h*0.50, w*0.30, h*0.31
    elif species == "Guppy":
        cx,cy,rx,ry = w*0.64, h*0.49, w*0.27, h*0.235
    elif species == "Betta":
        cx,cy,rx,ry = w*0.65, h*0.50, w*0.26, h*0.235
    elif species == "Molly":
        cx,cy,rx,ry = w*0.62, h*0.50, w*0.30, h*0.27
    elif species == "Pufferfish":
        cx,cy,rx,ry = w*0.60, h*0.53, w*0.34, h*0.36
    elif species == "NeonTetra":
        cx,cy,rx,ry = w*0.62, h*0.50, w*0.25, h*0.28
    elif species == "Corydoras":
        cx,cy,rx,ry = w*0.60, h*0.53, w*0.29, h*0.30
    elif species == "Catfish":
        cx,cy,rx,ry = w*0.57, h*0.56, w*0.33, h*0.25
    left = cx - rx
    right = cx + rx
    top = cy - ry
    bottom = cy + ry
    tail_x = 1.0
    sway = 1 if frame == 1 else 0
    # stage fin scale (fins/tails more elaborate with age)
    fin = [0.0, 0.70, 0.85, 1.0, 1.15][stage_idx]
    betta_flare = 1 if (species == "Betta" and frame == 1 and stage_idx >= 2) else 0
    if stage_idx == 1:
        # fry: slightly rounder, bigger head ratio
        ry *= 1.12

    def poly(pts, fill=255):
        d.polygon([(sf(x),sf(y)) for x,y in pts], fill=fill)

    if species == "Goldfish":
        # Two-lobed rounded fan tail with a visible notch.
        tail_len = max(1.0, left - 1.0)
        tail_rx = max(1.0, tail_len * 0.42)
        tail_cx = max(1.0 + tail_rx, left - tail_len * 0.55)
        lobe_ry = max(1.0, ry * (0.58 if stage_idx >= 2 else 0.62))
        sep = ry * (0.88 + 0.10 * fin)
        top_cy = cy - sep + sway * 0.7
        bot_cy = cy + sep + sway * 0.7
        d.ellipse(ellipse_bbox(tail_cx, top_cy, tail_rx, lobe_ry), fill=255)
        d.ellipse(ellipse_bbox(tail_cx, bot_cy, tail_rx, lobe_ry), fill=255)
        # central stem joins the body to the lobes; the outer notch stays open
        d.ellipse(ellipse_bbox(left - 1.3, cy, max(1.2, tail_len * 0.28), max(1.0, ry * 0.36)), fill=255)
        # rounded dorsal sail
        d.ellipse(ellipse_bbox(cx - rx * 0.15, top + ry * 0.10, rx * 0.52, ry * (0.34 + 0.12 * fin) + sway * 0.4), fill=255)
        # small anal fin
        d.ellipse(ellipse_bbox(cx - rx * 0.35, bottom - ry * 0.08, rx * 0.36, ry * (0.26 + 0.08 * fin) - sway * 0.3), fill=255)
    elif species == "Guppy":
        tw = tail_x
        ty_top = cy - ry * (1.25 + 0.45 * fin) + sway
        ty_bot = cy + ry * (1.25 + 0.45 * fin) + sway
        poly([(left + 0.9, cy - ry * 0.35), (tw, ty_top), (tw + 0.8, ty_top + ry * 0.5), (tw + 0.5, cy), (tw + 0.8, ty_bot - ry * 0.5), (tw, ty_bot), (left + 0.9, cy + ry * 0.35)])
        # dorsal (small)
        poly([(cx - rx * 0.45, top + ry * 0.15), (cx - rx * 0.05, top - ry * (0.45 + 0.25 * fin) + sway), (cx + rx * 0.35, top + ry * 0.15)])
        # anal
        poly([(cx - rx * 0.15, bottom - ry * 0.12), (cx - rx * 0.45, bottom + ry * (0.28 + 0.18 * fin)), (cx - rx * 0.8, bottom - ry * 0.12)])
    elif species == "Betta":
        # A large halfmoon veil tail with a center notch and small flowing fins.
        tail_len = max(1.0, left - 1.0)
        tail_cx = 1.0 + tail_len * 0.5
        tail_rx = tail_len * 0.5
        tail_ry = min((h - 2.0) * 0.5, ry * (1.68 + 0.12 * fin + 0.10 * betta_flare))
        tail_cy = cy + sway * 0.8
        tail_rx_eff = tail_rx * (1.0 + 0.10 * betta_flare)
        d.ellipse(ellipse_bbox(tail_cx, tail_cy, tail_rx_eff, tail_ry), fill=255)
        # Center notch splits the outer edge into two veil lobes.
        notch = max(0.65, tail_rx_eff * 0.32)
        d.ellipse(ellipse_bbox(1.25, tail_cy, notch, max(0.8, tail_ry * 0.23)), fill=0)
        # dorsal and anal veil fins (short, flowing; expanded on flare frames)
        d.ellipse(ellipse_bbox(cx - rx * 0.12, top + ry * 0.05 + sway * 0.5, rx * (0.58 + 0.08 * betta_flare), ry * (0.34 + 0.12 * fin + 0.12 * betta_flare)), fill=255)
        d.ellipse(ellipse_bbox(cx - rx * 0.25, bottom - ry * 0.05 + sway * 0.5, rx * (0.46 + 0.06 * betta_flare), ry * (0.28 + 0.10 * fin + 0.10 * betta_flare)), fill=255)
        # little pectoral silhouette
        d.ellipse(ellipse_bbox(cx + rx * 0.12, cy + ry * 0.32, rx * 0.24, ry * 0.16), fill=255)
    elif species == "Molly":
        tw = max(tail_x + 0.5, left - 1)
        ty_top = cy - ry * (0.85 + 0.25 * fin) + sway
        ty_bot = cy + ry * (0.85 + 0.25 * fin) + sway
        poly([(left + 0.5, cy - ry * 0.35), (tw + 0.8, ty_top), (tw + 0.2, cy), (tw + 0.8, ty_bot), (left + 0.5, cy + ry * 0.35)])
        d.ellipse(ellipse_bbox((tw + 0.7 + left) / 2 - (left - tw) * 0.1, cy, (left - tw) * 0.6, ry * 1.0), fill=255)
        # rounded dorsal
        poly([(cx - rx * 0.45, top + ry * 0.18), (cx - rx * 0.2, top - ry * (0.40 + 0.20 * fin) + sway), (cx + rx * 0.3, top + ry * 0.18)])
        d.ellipse(ellipse_bbox(cx - rx * 0.08, top - ry * (0.20 + 0.10 * fin) + sway, rx * 0.24, ry * 0.26), fill=255)
        # anal
        poly([(cx - rx * 0.05, bottom - ry * 0.12), (cx - rx * 0.3, bottom + ry * (0.28 + 0.16 * fin)), (cx - rx * 0.7, bottom - ry * 0.10)])
    elif species == "Pufferfish":
        # tiny rounded tail
        tw = left - (left - tail_x) * 0.55
        poly([(left + 0.3, cy - ry * 0.25), (tw, cy - ry * 0.75), (tw, cy + ry * 0.75), (left + 0.3, cy + ry * 0.25)])
        # tiny top/bottom fins
        poly([(cx - rx * 0.35, top + ry * 0.1), (cx - rx * 0.1, top - ry * 0.42 + sway), (cx + rx * 0.25, top + ry * 0.1)])
        poly([(cx - rx * 0.1, bottom - ry * 0.1), (cx + rx * 0.12, bottom + ry * 0.36 - sway), (cx + rx * 0.4, bottom - ry * 0.1)])
        # small spikes on top silhouette
        for k in range(3):
            sx = cx - rx * 0.45 + k * rx * 0.32
            sy = top + ry * 0.10
            poly([(sx - 0.7, sy + 0.4), (sx, sy - 0.7), (sx + 0.7, sy + 0.4)], fill=255)
    elif species == "NeonTetra":
        # Slim, forked tail with a pointed fork; the school's shared shape.
        tw = tail_x
        ty_top = cy - ry * (0.95 + 0.25 * fin) + sway
        ty_bot = cy + ry * (0.95 + 0.25 * fin) + sway
        poly([(left + 0.6, cy - ry * 0.28), (tw, ty_top), (tw + 1.0, cy - ry * 0.10), (tw, cy),
              (tw + 1.0, cy + ry * 0.10), (tw, ty_bot), (left + 0.6, cy + ry * 0.28)])
        # small triangular dorsal and anal fins
        poly([(cx - rx * 0.32, top + ry * 0.18), (cx - rx * 0.05, top - ry * (0.30 + 0.16 * fin) + sway),
              (cx + rx * 0.35, top + ry * 0.18)])
        poly([(cx - rx * 0.12, bottom - ry * 0.16), (cx - rx * 0.45, bottom + ry * (0.26 + 0.14 * fin)),
              (cx - rx * 0.72, bottom - ry * 0.10)])
    elif species == "Corydoras":
        # Short rounded tail with a bottom-heavy fan.
        tw = tail_x
        ty_top = cy - ry * (0.68 + 0.18 * fin) + sway
        ty_bot = cy + ry * (0.84 + 0.18 * fin) + sway
        poly([(left + 0.6, cy - ry * 0.30), (tw, ty_top), (tw + 0.6, cy - ry * 0.15),
              (tw + 0.2, cy + ry * 0.05), (tw + 0.6, cy + ry * 0.35), (tw, ty_bot), (left + 0.6, cy + ry * 0.32)])
        # low triangular dorsal with a rounded base
        poly([(cx - rx * 0.40, top + ry * 0.15), (cx - rx * 0.05, top - ry * (0.46 + 0.16 * fin) + sway),
              (cx + rx * 0.34, top + ry * 0.20)])
        d.ellipse(ellipse_bbox(cx - rx * 0.10, top + ry * 0.10, rx * 0.24, ry * 0.20), fill=255)
        # small anal fin
        poly([(cx - rx * 0.05, bottom - ry * 0.12), (cx - rx * 0.35, bottom + ry * (0.28 + 0.14 * fin)),
              (cx - rx * 0.68, bottom - ry * 0.08)])
        # short, fine barbels that stay inside the canvas
        bx = right - rx * 0.04
        by = cy + ry * 0.26
        d.line([(bx - 0.6, by), (right + 1.2, by + ry * 0.30 + sway * 0.25)], fill=255, width=1)
        d.line([(bx - 0.8, by + 0.6), (right + 0.8, by + ry * 0.70)], fill=255, width=1)
    elif species == "Catfish":
        # small tail
        poly([(left + 0.5, cy - ry * 0.3), (tail_x, cy - ry * 0.85 + sway), (tail_x, cy + ry * 0.85 + sway), (left + 0.5, cy + ry * 0.3)])
        # small dorsal
        poly([(cx - rx * 0.35, top + ry * 0.2), (cx - rx * 0.05, top - ry * (0.45 + 0.2 * fin) + sway), (cx + rx * 0.3, top + ry * 0.2)])
        # anal fin
        poly([(cx - rx * 0.3, bottom - ry * 0.1), (cx - rx * 0.55, bottom + ry * (0.25 + 0.15 * fin)), (cx - rx * 0.85, bottom - ry * 0.05)])
        # barbels (thin lines)
        bx = right - rx * 0.10
        by = cy + ry * 0.20
        d.line([(bx - 1, by), (right + 1.0, by + ry * 0.45 + sway * 0.3)], fill=255, width=1)
        d.line([(bx - 1, by + 0.6), (right + 0.4, by + ry * 0.85)], fill=255, width=1)
        if stage_idx >= 2:
            d.line([(bx - 2.0, by - 0.4), (right - 0.4, by - ry * 0.35)], fill=255, width=1)
    # body over fins
    d.ellipse(ellipse_bbox(cx,cy,rx,ry), fill=255)
    return im, (cx,cy,rx,ry,left,right)

def details(species, stage_idx, frame, w, h, geom, sil):
    d = Image.new('L',(w,h),0)
    dr = ImageDraw.Draw(d)
    cx,cy,rx,ry,left,right = geom
    top=cy-ry; bottom=cy+ry
    sway = 1 if frame==1 else 0
    fin = [0.0, 0.70, 0.85, 1.0, 1.15][stage_idx]
    # helper to set pixels
    def px(x,y,color=255):
        x,y=sf(x),sf(y)
        if 0<=x<w and 0<=y<h:
            dr.point((x,y), fill=color)
    def line(pts, width=1, color=255):
        dr.line([(sf(x),sf(y)) for x,y in pts], fill=color, width=width)
    def rect(x0,y0,x1,y1,color=255):
        dr.rectangle([sf(x0),sf(y0),sf(x1),sf(y1)], fill=color)
    if stage_idx == 0:
        shift = 1 if frame == 1 and w >= 12 else 0
        cx,cy,rx,ry,_,_ = geom
        if species == "Goldfish":
            # little round roe cluster
            for dx,dy in [(-1.5,-1.5),(0.6,-2.0),(-0.4,0.6),(1.2,0.5)]:
                rect(cx+dx,cy+dy,cx+dx,cy+dy)
        elif species == "Guppy":
            for dx,dy in [(-1.8,-3.0),(-0.2,-1.0),(1.2,-4.0),(-1.2,1.5),(0.8,3.0),(0.2,0.0)]:
                rect(cx+dx,cy+dy,cx+dx,cy+dy)
        elif species == "Betta":
            line([(cx-2.2,cy-3.8),(cx-0.4,cy-1.2),(cx-1.2,cy+1.5),(cx+1.4,cy+3.8)])
        elif species == "Molly":
            for dx in (-1.8, 1.2):
                line([(cx+dx, cy-3.2),(cx+dx+0.3, cy+3.2)])
        elif species == "Pufferfish":
            # star-ish spots
            for dx,dy in [(-1.2,-1.6),(1.0,-1.0),(-0.6,1.4),(1.2,1.4)]:
                rect(cx+dx,cy+dy,cx+dx,cy+dy)
        elif species == "NeonTetra":
            # A dark horizontal neon-tetra band and a tail-base fleck.
            line([(cx - rx * 0.70, cy - 0.3), (cx + rx * 0.45, cy - 0.3)], 1)
            rect(cx + rx * 0.30, cy + ry * 0.32, cx + rx * 0.55, cy + ry * 0.32)
        elif species == "Corydoras":
            # Armoured corydoras egg: two rows of dark flecks.
            for dx, dy in [(-0.9, -1.4), (0.7, -0.9), (-0.2, 0.3), (1.0, 0.9), (-1.1, 1.2)]:
                rect(cx + dx, cy + dy, cx + dx, cy + dy)
        elif species == "Catfish":
            line([(cx-2.6,cy+2.0),(cx-0.8,cy+2.6),(cx+1.2,cy+2.0),(cx+2.7,cy+2.6)])
        return d
    # body details
    if species in ("NeonTetra", "Corydoras"):
        eye_size = 2 if stage_idx >= 3 else 1
    else:
        eye_size = 1 if stage_idx == 1 else 2
    eye_x_frac = 0.62 if species == "Catfish" else (0.50 if species == "NeonTetra" else 0.44)
    eye_y_frac = 0.15 if species == "Catfish" else 0.25
    ex = cx + rx * eye_x_frac
    ey = cy - ry * eye_y_frac
    exi, eyi = sf(ex), sf(ey)
    # tail pattern and fin rays
    tail_region = (sf(1), sf(top), max(1, sf(left)))
    if species == "Goldfish":
        # subtle rear-body scales for juvenile+
        if stage_idx >= 2:
            step = 2
            xs = np.arange(cx - rx * 0.70, cx + rx * 0.35, step)
            ys = np.arange(cy - ry * 0.25, cy + ry * 0.55, step)
            for i, y in enumerate(ys):
                for j, x in enumerate(xs):
                    if (i + j) % 2 == 0:
                        px(x, y, 255)
        # fan rays in the two tail lobes
        tail_len = max(1.0, left - 1.0)
        tail_rx = max(1.0, tail_len * 0.42)
        tail_cx = max(1.0 + tail_rx, left - tail_len * 0.55)
        sep = ry * (0.88 + 0.10 * fin)
        line([(left - 0.5, cy - ry * 0.12), (tail_cx - tail_rx * 0.35, cy - sep + sway * 0.7)], 1)
        line([(left - 0.5, cy + ry * 0.12), (tail_cx - tail_rx * 0.35, cy + sep + sway * 0.7)], 1)
        line([(left - 0.5, cy), (tail_cx - tail_rx * 0.7, cy + sway * 0.7)], 1)
        # dorsal ray
        line([(cx - rx * 0.25, top + ry * 0.35), (cx - rx * 0.1, top - ry * 0.25 + sway * 0.4)], 1)
    elif species == "Guppy":
        # spotted tail
        if stage_idx >= 2:
            spots = [(-0.55, -0.75), (-0.25, -0.3), (-0.70, 0.15), (-0.30, 0.65), (-0.10, -0.95)]
            for fx,fy in spots:
                tx = left + (1-left)*abs(fx)
                ty = cy + ry*fy*1.35 + sway*0.5
                rect(tx,ty,tx+ (1 if stage_idx>=4 and abs(fy)<0.5 else 0), ty)
        # tail rays
        tw=1.0
        line([(left-0.3, cy-ry*0.15),(tw+0.5, cy-ry*1.1+sway)],1)
        line([(left-0.3, cy),(tw+0.4, cy+sway)],1)
        line([(left-0.3, cy+ry*0.15),(tw+0.5, cy+ry*1.1+sway)],1)
        # side stripe
        if stage_idx >= 3:
            line([(left, cy+ry*0.25),(right-1.5, cy+ry*0.25)],1)
    elif species == "Betta":
        # A few clean veil rays (no dense clutter).
        tail_len = max(1.0, left - 1.0)
        tail_cx = 1.0 + tail_len * 0.5
        tail_rx = tail_len * 0.5
        tail_ry = min((h - 2.0) * 0.5, ry * (1.68 + 0.12 * fin))
        line([(left - 0.5, cy - ry * 0.2), (1.0 + tail_rx * 0.55, cy - tail_ry * 0.78 + sway * 0.8)], 1)
        line([(left - 0.5, cy + ry * 0.2), (1.0 + tail_rx * 0.55, cy + tail_ry * 0.78 + sway * 0.8)], 1)
        line([(cx - rx * 0.25, top + ry * 0.25), (cx - rx * 0.05, top - ry * 0.48 + sway * 0.5)], 1)
        # slim body accent
        line([(left + 0.4, cy + ry * 0.1), (cx + rx * 0.1, cy + ry * 0.1)], 1)
    elif species == "Molly":
        # bold vertical bars
        bars = 3
        if stage_idx == 1: bars=2
        elif stage_idx == 2: bars=3
        bar_xs = np.linspace(cx-rx*0.65, cx+rx*0.45, bars)
        y0 = cy-ry*0.60; y1 = cy+ry*0.60
        for bx in bar_xs:
            line([(bx, y0),(bx, y1)],1)
        if stage_idx >= 4:
            for dx,dy in [(-rx*0.2,-ry*0.1),(rx*0.15,ry*0.4),(-rx*0.55,ry*0.35)]:
                px(cx+dx,cy+dy,255)
        # tail rays
        line([(left-0.2, cy-ry*0.1),(max(1, left-2), cy-ry*0.7+sway)],1)
        line([(left-0.2, cy+ry*0.1),(max(1, left-2), cy+ry*0.7+sway)],1)
    elif species == "Pufferfish":
        # spots
        for dx,dy in [(-0.45,-0.25),(0.10,0.35),(-0.2,0.45),(0.35,-0.15),(0.45,0.45),(-0.55,0.15)]:
            px(cx+dx*rx, cy+dy*ry,255)
        # belly line
        line([(cx-rx*0.45, cy+ry*0.5),(cx+rx*0.35, cy+ry*0.55)],1)
        # tail ray
        line([(left-0.2, cy),(max(1,left-2), cy+sway)],1)
    elif species == "NeonTetra":
        # Bold lateral stripe, a second lower stripe, and the tail-base spot.
        line([(left + 0.7, cy - ry * 0.08), (cx + rx * 0.58, cy - ry * 0.08)], 1)
        if stage_idx >= 2:
            line([(left + 1.0, cy + ry * 0.34), (cx - rx * 0.28, cy + ry * 0.34)], 1)
        rect(left + 0.34, cy + ry * 0.10, left + 1.5, cy + ry * 0.45)
        # Fork rays and a dorsal ray.
        line([(left, cy - ry * 0.05), (max(1, left - 2), cy - ry * 0.85 + sway)], 1)
        line([(left, cy + ry * 0.05), (max(1, left - 2), cy + ry * 0.85 + sway)], 1)
        line([(cx - rx * 0.20, top + ry * 0.30), (cx - rx * 0.04, top - ry * 0.24 + sway)], 1)
        if stage_idx >= 2:
            # fine gill line and tiny pectoral accent
            line([(cx + rx * 0.28, cy - ry * 0.30), (cx + rx * 0.18, cy + ry * 0.18)], 1)
            px(cx - rx * 0.10, cy + ry * 0.48, 255)
    elif species == "Corydoras":
        # Armoured plate flecks: spotted rather than the Catfish's bars.
        spots = [(-0.52, -0.25), (-0.18, -0.38), (0.16, -0.22), (0.40, -0.42),
                 (-0.38, 0.30), (0.02, 0.42), (0.34, 0.28), (-0.05, 0.02)]
        for dx, dy in spots:
            if stage_idx >= 2:
                px(cx + dx * rx, cy + dy * ry, 255)
        # dark dorsal-base patch
        line([(cx - rx * 0.28, top + ry * 0.34), (cx + rx * 0.04, top + ry * 0.34)], 1)
        # tail rays
        line([(left - 0.1, cy - ry * 0.10), (max(1, left - 2), cy - ry * 0.62 + sway)], 1)
        line([(left - 0.1, cy + ry * 0.10), (max(1, left - 2), cy + ry * 0.72 + sway)], 1)
        # barbels are part of the silhouette; add a second lip line here
        line([(cx + rx * 0.72, cy + ry * 0.34), (cx + rx * 0.93, cy + ry * 0.48)], 1)
        if stage_idx >= 2:
            line([(cx + rx * 0.34, cy - ry * 0.32), (cx + rx * 0.22, cy + ry * 0.20)], 1)
    else:  # Catfish
        # two body bands and spots
        for dx in (-0.15, 0.30):
            line([(cx+dx*rx, cy-ry*0.55),(cx+dx*rx+0.3, cy+ry*0.55)],1)
        for dx,dy in [(-0.45,-0.15),(0.05,0.2),(0.5,-0.1)]:
            px(cx+dx*rx, cy+dy*ry, 255)
        # whisker/dark accents
        bx = right - rx*0.10; by=cy+ry*0.20
        line([(bx-1, by),(right+1.0, by+ry*0.45+sway*0.3)],1)
        line([(bx-1, by+0.6),(right+0.4, by+ry*0.85)],1)
        if stage_idx >= 2: line([(bx-2, by-0.4),(right-0.4, by-ry*0.35)],1)
    # Extra gill and pectoral accents for the larger community fish.
    if stage_idx >= 2 and species in ("Goldfish", "Guppy", "Molly", "Pufferfish", "Catfish"):
        line([(cx + rx * 0.30, cy - ry * 0.30), (cx + rx * 0.19, cy + ry * 0.20)], 1)
        px(cx - rx * 0.06, cy + ry * 0.48, 255)
    # eye (draw last, black with glint for 2x2)
    if eye_size == 1:
        rect(exi, eyi, exi, eyi, 255)
    else:
        rect(exi, eyi, exi+1, eyi+1, 255)
        dr.point((exi, eyi), fill=0)  # white glint
    # mouth hint
    if species not in ("Catfish", "Corydoras"):
        mx=sf(cx+rx*0.82); my=sf(cy+ry*(0.12 if species!="Pufferfish" else 0.25))
        if 0<=mx<w and 0<=my<h:
            dr.point((mx,my), fill=255)
    return d

def masks(species, stage_idx, frame, w,h):
    sil_im, geom = silhouette(species, stage_idx, frame, w,h)
    det_im = details(species, stage_idx, frame, w,h, geom, sil_im)
    s = np.array(sil_im) > 0
    det = np.array(det_im) > 0
    # clip details to silhouette
    det = det & s
    padded = np.pad(s, 1, constant_values=False)
    boundary = np.zeros_like(s)
    for dy,dx in [(-1,0),(1,0),(0,-1),(0,1)]:
        neigh = padded[1+dy:1+dy+h, 1+dx:1+dx+w]
        boundary |= s & ~neigh
    outline = boundary | det
    return s, outline

def rows_to_ints(mask):
    h,w = mask.shape
    rows=[]
    for y in range(h):
        bits=0
        for x in range(w):
            if mask[y,x]:
                bits |= 1 << (w-1-x)
        rows.append(bits)
    return rows

def make_preview(outpath):
    scale=7
    cellw=30*scale; cellh=22*scale
    cols=5; rows=len(SPECIES)*2
    labelh=18; pad=10
    W=pad+cols*(cellw+pad); H=pad+rows*(cellh+labelh+pad)
    img=Image.new('RGB',(W,H),'white')
    dr=ImageDraw.Draw(img)
    for si,sp in enumerate(SPECIES):
        for fr in (0,1):
            row=si*2+fr
            for gi in range(len(STAGES)):
                st, w, h = stage_dims(sp, gi)
                sil, outline = masks(sp,gi,fr,w,h)
                x0=pad+gi*(cellw+pad)+(cellw-w*scale)//2
                y0=pad+row*(cellh+labelh+pad)+labelh+(cellh-h*scale)//2
                for y in range(h):
                    for x in range(w):
                        if sil[y,x]:
                            dr.rectangle([x0+x*scale, y0+y*scale, x0+(x+1)*scale-1, y0+(y+1)*scale-1], fill=(245,245,245))
                for y in range(h):
                    for x in range(w):
                        if outline[y,x]:
                            dr.rectangle([x0+x*scale, y0+y*scale, x0+(x+1)*scale-1, y0+(y+1)*scale-1], fill=(0,0,0))
                dr.text((pad+gi*(cellw+pad)+4, y0-labelh+1), f"{sp} {st} f{fr}", fill=(0,0,0))
    img.save(outpath)

def cxx_header():
    out = []
    out.append('#pragma once\n')
    out.append('// Generated by scripts/gen_fish_sprites.py. Do not edit by hand.\n')
    out.append('// 1-bit stage sprites: 8 species x 5 growth stages x 2 animation frames.\n')
    out.append('#include <GfxRenderer.h>\n')
    out.append('#include <cstdint>\n\n')
    out.append('namespace fishart {\n\n')
    out.append('inline constexpr int kStageSpeciesCount = 8;\n')
    out.append('inline constexpr int kStageGrowthCount = 5;\n')
    out.append('inline constexpr int kStageFrameCount = 2;\n\n')
    out.append('struct StageSprite {\n')
    out.append('  const uint32_t* outline;\n')
    out.append('  const uint32_t* fill;\n')
    out.append('  uint8_t width;\n')
    out.append('  uint8_t height;\n')
    out.append('};\n\n')
    for sp in SPECIES:
        for gi in range(len(STAGES)):
            st, w, h = stage_dims(sp, gi)
            for fr in (0, 1):
                sil, outline = masks(sp, gi, fr, w, h)
                fillrows = rows_to_ints(sil)
                outrows = rows_to_ints(outline)
                for kind, rows in (('Out', outrows), ('Fill', fillrows)):
                    out.append(f'inline constexpr uint32_t k{sp}{st}{kind}{fr}[{h}] = {{\n')
                    for i, v in enumerate(rows):
                        out.append(f'    0x{v:08X}u' + (',' if i != len(rows)-1 else '') + '\n')
                    out.append('};\n')
            out.append('\n')
    out.append('inline constexpr StageSprite kStageSprites[kStageSpeciesCount][kStageGrowthCount][kStageFrameCount] = {\n')
    for si, sp in enumerate(SPECIES):
        out.append(f'  {{ // {sp}\n')
        for gi in range(len(STAGES)):
            st, w, h = stage_dims(sp, gi)
            out.append(f'    {{ // {st}\n')
            for fr in (0,1):
                comma = ',' if fr == 0 else ''
                out.append(f'      {{k{sp}{st}Out{fr}, k{sp}{st}Fill{fr}, {w}, {h}}}{comma}\n')
            out.append('    },\n' if gi != len(STAGES)-1 else '    }\n')
        out.append('  },\n' if si != len(SPECIES)-1 else '  }\n')
    out.append('};\n\n')
    out.append('inline constexpr int kStageDisplayWidth[kStageSpeciesCount][kStageGrowthCount] = {\n')
    for sp in SPECIES:
        dims = [stage_dims(sp, gi)[1] * 2 for gi in range(len(STAGES))]
        out.append('    {' + ', '.join(str(v) for v in dims) + '},\n')
    out.append('};\n')
    out.append('inline constexpr int kStageDisplayHeight[kStageSpeciesCount][kStageGrowthCount] = {\n')
    for sp in SPECIES:
        dims = [stage_dims(sp, gi)[2] * 2 for gi in range(len(STAGES))]
        out.append('    {' + ', '.join(str(v) for v in dims) + '},\n')
    out.append('};\n\n')
    out.append('inline int stageDisplayWidth(uint8_t species, uint8_t growth) {\n')
    out.append('  if (species >= kStageSpeciesCount) species = 0;\n')
    out.append('  return kStageDisplayWidth[species][(growth < kStageGrowthCount) ? growth : 0];\n')
    out.append('}\n')
    out.append('inline int stageDisplayHeight(uint8_t species, uint8_t growth) {\n')
    out.append('  if (species >= kStageSpeciesCount) species = 0;\n')
    out.append('  return kStageDisplayHeight[species][(growth < kStageGrowthCount) ? growth : 0];\n')
    out.append('}\n\n')
    out.append('inline const StageSprite& stageSprite(uint8_t species, uint8_t growth, uint8_t frame) {\n')
    out.append('  if (species >= kStageSpeciesCount) species = 0;\n')
    out.append('  if (growth >= kStageGrowthCount) growth = 0;\n')
    out.append('  return kStageSprites[species][growth][frame & 1u];\n')
    out.append('}\n\n')
    out.append('''// Draw a 1-bit mask using horizontal runs: far fewer fillRect calls than per-pixel
// drawing, which matters on the no-PSRAM C3.
inline void drawMaskRuns(GfxRenderer& r, const uint32_t* rows, int w, int h, int x, int y, int scale, bool flipX,
                         bool fg) {
  for (int row = 0; row < h; ++row) {
    const uint32_t bits = rows[row];
    int runStart = -1;
    for (int col = 0; col <= w; ++col) {
      const bool on = col < w && ((bits >> (flipX ? col : (w - 1 - col))) & 1u) != 0;
      if (on) {
        if (runStart < 0) runStart = col;
      } else if (runStart >= 0) {
        r.fillRect(x + runStart * scale, y + row * scale, (col - runStart) * scale, scale, fg);
        runStart = -1;
      }
    }
  }
}

template <int H>
inline void drawSpriteRuns(GfxRenderer& r, const uint32_t (&rows)[H], int w, int x, int y, int scale, bool flipX = false,
                           bool fg = true) {
  drawMaskRuns(r, rows, w, H, x, y, scale, flipX, fg);
}

inline void drawStageSprite(GfxRenderer& r, uint8_t species, uint8_t growth, uint8_t frame, int x, int y, int scale,
                            bool flipX = false) {
  const StageSprite& sprite = stageSprite(species, growth, frame);
  drawMaskRuns(r, sprite.fill, sprite.width, sprite.height, x, y, scale, flipX, false);
  drawMaskRuns(r, sprite.outline, sprite.width, sprite.height, x, y, scale, flipX, true);
}

}  // namespace fishart
''')
    return ''.join(out)

if __name__ == '__main__':
    import sys
    root = Path(__file__).resolve().parent.parent
    outpath = Path(sys.argv[1]) if len(sys.argv) > 1 else root / 'src/activities/plugins/FishPetStageSprites.h'
    outpath.write_text(cxx_header())
    if len(sys.argv) > 2:
        make_preview(sys.argv[2])
    print(outpath)
