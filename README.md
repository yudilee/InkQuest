# InkQuest

**InkQuest** is a custom **CrossInk `v2.0.0`** firmware fork for the **Xteink X3 & X4** (ESP32-C3) e-ink readers. It keeps all original CrossInk reading features (EPUB, XTC, TXT, OPDS, KOReader Sync, WebDAV, Plugins) while adding:

1. **Visual Novel & Interactive Fiction Engine (`.vnpack` v1 & v2)** — Ren'Py & ChoiceScript games on e-ink
2. **E-Ink Virtual Aquarium (`Fish Tank`)** — Read-to-Earn Tamagotchi with Fixed-Species Growth, a Schooling Community & Live Sleep Screen
3. **Offline-First RSS Reader & Web Feed Manager** — Wi-Fi sync & auto-disconnect, full-text fetch, and `/rss` web editor

---

## Screenshots

### Home Menu
<p align="center">
  <img src="docs/screenshots/home.png" width="240" alt="InkQuest Home Menu" />
</p>

### Visual Novel & ChoiceScript Engine (`.vnpack`)
| Ren'Py 4-Grayscale Scene | 12-Slot Save/Load Thumbnails | ChoiceScript Stats & Images |
| :---: | :---: | :---: |
| <img src="docs/screenshots/vn_scene.png" width="240" alt="Ren'Py VN Scene" /> | <img src="docs/screenshots/vn_save_slots.png" width="240" alt="12-Slot Save/Load" /> | <img src="docs/screenshots/vn_stats.png" width="240" alt="ChoiceScript Stats" /> |

### E-Ink Virtual Aquarium (`Fish Tank`)
| Growth-Stage Sprite Sheet (8 species × Egg → Elder × 2 frames) | Live Tank at Rank 8 |
| :---: | :---: |
| <img src="docs/screenshots/fishpet_growth_stages.png" width="420" alt="Growth-stage sprite art sheet" /> | <img src="docs/screenshots/fishpet_tank_rank8.png" width="230" alt="Live aquarium with community and scenery at rank 8" /> |
| Decor, Crew, Toolbar & Floating-Heart Icons | Hardscape, Plants & Puffed Pufferfish Stages |
| :---: | :---: |
| <img src="docs/screenshots/fishpet_decor_icons.png" width="300" alt="Redrawn decor, algae crew, toolbar and heart icons" /> | <img src="docs/screenshots/fishpet_scenery_puffer.png" width="420" alt="Hardscape, swaying plants and bloated pufferfish stages" /> |

<p align="center">
  <img src="docs/screenshots/fishpet_start_fresh.png" width="230" alt="Start Fresh confirmation dialog over the live tank" />
  <img src="docs/screenshots/fishpet_mystery_egg.png" width="230" alt="Mystery Egg hatch reveal showing a new tankmate" />
  <img src="docs/screenshots/fishpet_egg_cadence.png" width="230" alt="Tank Menu with the egg cadence choices" />
  <img src="docs/screenshots/fishpet_tank_info.png" width="230" alt="Tank Info overlay with rank, care, groups, egg progress, age and sleep mode" />
</p>

### Offline-First RSS Reader
| Feeds & Unread Badges | Articles List | Paginated Article Reader |
| :---: | :---: | :---: |
| <img src="docs/screenshots/rss_feeds.png" width="240" alt="RSS Feeds" /> | <img src="docs/screenshots/rss_articles.png" width="240" alt="RSS Articles" /> | <img src="docs/screenshots/rss_reader.png" width="240" alt="RSS Reader" /> |

---

## Key Features

### Visual Novel & ChoiceScript Engine (`.vnpack`)
- **Ren'Py (`.vnpack` v1):** Streaming 4-level grayscale backgrounds & sprites with FAT32 cluster-walk seek optimization for large 500 MB+ packs, Start Menu / Chapter Select, Gallery, Auto-Skip, Quick-Save, nameplate styling, and periodic ghosting cleanup.
- **ChoiceScript (`.vnpack` v2):** ChoiceScript v2 VM (`CsVm`) supporting `*image`, `choicescript_stats`, percent expressions, dual-handle streaming, proportional image scaling, and 1-tap front-button navigation.
- **12-Slot Save/Load:** Scene-capture thumbnails, text snippets, overwrite confirmation, and Home/Library carousel integration.
- **Game Converter:** Use [**vnpack-studio**](https://github.com/yudilee/vnpack-studio) (Linux / Windows / macOS GUI + CLI converters) to pack your Ren'Py or ChoiceScript games into `.vnpack` files.

### E-Ink Virtual Aquarium (`Fish Tank`)
- **9-Slot Toolbar:** Feed, Clean, Filter, Medicine, Play (pearl toy), Tank Light, Sleep Screen, **Eggs**, and **Fresh**. Holding Confirm opens the **Tank Menu**: Egg cadence selects 3, 5, or 10 finished books per egg, **Refresh screen (de-ghost)** runs a manual HALF refresh, and **Tank info** shows the current fish/rank/egg/age summary. Fresh opens a `Start Fresh?` confirmation whose default is Cancel; choosing Start Fresh erases `/.crosspoint/fishpet.dat`, resets growth, care, rank, tool XP, age, sleep mode, eggs and bonus tankmates, then returns to the four-species starter chooser. Cancelling, or a save-erase failure, leaves the current tank untouched.
- **Fixed-Species Growth:** Choose one of four starter species once; it never morphs into another species. Care grows it through **Egg → Fry → Juvenile → Adult → Elder** with dedicated 1-bit line-art stage sprites generated from source sheets in `assets/fishpet/` (detail, fins, markings, 2-frame motion, body bob), size-aware movement, and growth/rank celebration sparkles.
- **Tank Ranks & Community:** Ranks 1–8 now add fixed-species community groups and richer scenery. Ranks 2–5 unlock the Guppy, Molly, Pufferfish, and Catfish; rank 6 adds a **Neon Tetra school of three**; rank 7 adds a **Corydoras pair**; rank 8 adds a **Betta** (skipped if your main fish is already a Betta). Ranks 2–8 also unlock the Castle/Chest milestones plus Anubias Nana, Amazon Sword, Java Fern, Dwarf Hairgrass, Hornwort, Cryptocoryne, a driftwood arch, dragon stone, and a slate cave over the existing Vallisneria, Rotala, Java Moss, and shrimp/snail crew.
- **Species Behavior:** Neon Tetras swim as a tight mid-water school sharing direction and formation; Corydoras school along the sand and periodically rise together to the surface, then settle back down; the Betta is strictly solitary (one per tank) with a flaring display pose. Other species get distinct depth bands, speeds, and idle drift. Pufferfish periodically or reactively bloat into dedicated puffed sprites.
- **Aquarium Effects & Scenery:** Four-phase water shimmer, staggered two-frame plant sway, chest bubbles, plant pearling on healthy lit tanks, community feeding frenzies, Corydoras/Catfish foraging toward waste, Clean sparkle cleanup, a six-bubble Filter sweep, and a floating Play heart add life without changing the care model. Sleep clears transient effects. New source-sheet art redraws the skyline plants (9 species), driftwood arch, dragon stone, slate cave, castle/chest, shrimp/snail crew, 28×28 toolbar icons, and floating heart.
- **Read-to-Earn:** Reading EPUB, XTC, or VN books awards `+2 Care`; effective tools award `+1 XP` per tool with a 30-minute cooldown and an 8-XP daily cap. Live and offline decay/sickness use one shared time model, with next-growth/next-rank and tool-XP progress shown in the tank.
- **Reading Mystery Eggs:** The Tank Menu sets the cadence to **3, 5, or 10 finished books** per egg (default 3) from the aggregated reading stats; the first activation backfills up to 3 eggs for earlier reading, and up to 9 can wait unopened. The Eggs tool opens one manually with a hatch reveal, while the info row shows `Next egg x/y` or `Eggs full` and the menu hint. Each egg hatches one bonus individual of an already-unlocked **non-Betta** tankmate species (one bonus per species); if no tankmate is unlocked the egg waits, and once all eligible species have their bonus the egg becomes a `+5 Care` treat. Start Fresh clears pending eggs and bonus tankmates but keeps the chosen cadence.
- **Device-Profile Polish:** Run-length-blitted packed-mask 1-bit line-art sprites and scenery at native 1× display size for all eight species (12–66 px wide across fish stages; Neon Tetras and Corydoras use smaller species-specific sizes), redrawn 28×28 toolbar icons, **automatic `FAST_REFRESH`-only partial updates** for the tank and fish sleep screens (no periodic HALF/full cleanup; gradual e-ink ghosting is the accepted tradeoff). The Tank Menu's **Refresh screen (de-ghost)** action is manual-only and never runs automatically; adaptive cadence (`900ms` active → `4s` idle → `10s` sleeping), an intentional battery-saving `20s` auto-pause after no input (any button resumes), adaptive input polling (`80ms` active, `250ms` paused/sleeping), and sleep-screen modes `OFF → Static → 30m → 1h` (the old 15m choice is retired). The sleep screen uses the same community roster/scenery renderer and never writes state on timer wakes.
- **Save Safety:** New `FSH3` save format with in-place `FSH2` migration (`FSH2` stage maps to a fixed species; old Egg/Fry saves ask once for a species), 60s debounced writes plus milestone/exit/pause saves, and no state writes on sleep-screen timer wake. Reading-egg state uses the trailing padding of the existing 64-byte `FSH3` record, so the save size and magic stay unchanged. The Fresh action deliberately removes the save before returning to the chooser; exiting the chooser without choosing a species leaves no save file.

### Offline-First RSS Reader & Web Feed Manager
- **Zero-Idle-Wi-Fi Sync:** Connects to Wi-Fi via `NetworkBootTarget::RSS`, downloads RSS 2.0 / Atom feeds (with `<![CDATA[...]]>` support and automatic full-text extraction for the newest unread items), and **immediately turns Wi-Fi off**.
- **Smart Persistence:** Hash-based Read/Unread and Starred preservation across syncs, item merging, age-based auto-cleanup (`keep` days), and per-feed error status (`!`).
- **Readable Full Articles:** Fetches the newest unread article pages with a bounded 320 KiB response window, strips scripts/navigation/footer chrome, and caches up to 8 KiB of clean text per article as a sidecar; the feed cache keeps the short RSS summary as fallback.
- **Comfortable Reading:** `[ All Unread ]` virtual feed, 2-line wrapped titles, real reader fonts (`S / Reader / L / XL`), progress bar, per-article page memory, and Hold Select for an article-link **QR Code**.
- **Web Feed Manager (`http://<device-ip>/rss`):** Built into CrossInk's File Transfer web portal with add/edit/delete/reorder, starter catalog, and browser-side **OPML import/export**.

---

## Differences from Original CrossInk (`v2.0.0`)

- Built-in **Lexend Deca** bitmaps were removed from flash (~512 KB freed, leaving ~523 KB free in the OTA partition), and the default reader font was set to **Bitter**.
- **Lexend Deca** `.cpfont` files (`sizes 8–20`, all 4 styles) can be placed in `/fonts/Lexend Deca/` on your SD card and selected in Reader Settings.
- See [CHANGELOG.md](CHANGELOG.md) for the complete list of additions and changes.

---

## Building

Built with PlatformIO (ESP32-C3 `default` environment and native `simulator`):

```bash
# Build ESP32-C3 universal X3/X4 firmware
pio run -e default

# Build desktop simulator
pio run -e simulator
```

### Regenerating Fish Tank sprites and scenery

The 1-bit source-sheet pipeline uses Pillow, NumPy, and SciPy (`pip install -r scripts/requirements.txt`):

```bash
python3 scripts/gen_fish_sprites.py --previews
# Headers are generated byte-packed; run clang-format on them after regeneration.
PATH=/path/to/clang-format-21:$PATH ./bin/clang-format-fix -g
```

Source sheets live in `assets/fishpet/` and generated headers are
`FishPetStageSprites.h`, `FishPetSprites.h`, and `FishPetScenerySprites.h`.
Preview sheets are written to `docs/screenshots/`.

## Testing

```bash
# ChoiceScript v2 VM host tests (no hardware, no PlatformIO)
g++ -std=c++17 -O1 -Isrc/vn/v2 \
  test/vn2/test_csvm.cpp src/vn/v2/CsVm.cpp src/vn/v2/VnPack2.cpp \
  -o /tmp/test_csvm && /tmp/test_csvm

# Simulator VN smoke: v1 grayscale, v2 choices/gosub_scene, save + resume
python3 scripts/run_simulator_smoke_test.py --vn --no-build

# Simulator RSS sync: valid/HTML/full-text feeds, extracted sidecar, full article open
python3 scripts/test_rss_sync.py
```

The VN smoke pack fixtures live in `test/vn/fixtures/` and are regenerated by
`tests/vn_fixtures.py` in the companion toolchain repository. CI runs the host
tests and the simulator smoke on every pull request.

---

## Credits

Based on [CrossInk](https://github.com/uxjulia/CrossInk) (`v2.0.0`).  
Built using **Antigravity** and other AI agent.
