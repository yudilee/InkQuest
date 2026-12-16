# InkQuest

**InkQuest** is a custom **CrossInk `v2.0.0`** firmware fork for the **Xteink X3 & X4** (ESP32-C3) e-ink readers. It keeps all original CrossInk reading features (EPUB, XTC, TXT, OPDS, KOReader Sync, WebDAV, Plugins) while adding:

1. **Visual Novel & Interactive Fiction Engine (`.vnpack` v1 & v2)** — Ren'Py & ChoiceScript games on e-ink
2. **E-Ink Virtual Aquarium (`Fish Tank`)** — Read-to-Earn Tamagotchi with Eco refresh & Live Sleep Screen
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
| Interactive Tank & Species | Live / Static Sleep Screen |
| :---: | :---: |
| <img src="docs/screenshots/aquarium.png" width="240" alt="Virtual Aquarium" /> | <img src="docs/screenshots/aquarium_sleep.png" width="240" alt="Aquarium Sleep Screen" /> |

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
- **7-Tool Toolbar:** Feed, Clean, Filter/Decor (Castle, Treasure Chest, Both), Medicine, Play (pearl toy), Tank Light, and Sleep Screen.
- **Species & Growth:** Egg → Baby Fry → Goldfish / Guppy / Betta / Molly + community fish (LVL 2–5: Guppy, Molly, Pufferfish, Catfish) + Shrimp & Snail algae crew + Vallisneria, Rotala & Java Moss.
- **Read-to-Earn:** Reading EPUB, XTC, or VN books awards `+2 Care` points toward aquarium progression, with anti-spam tool rules and 5-minute clean-tank streaks.
- **Battery Optimization & Live Sleep Screen:** `FAST_REFRESH` animation, adaptive Eco refresh (`750ms` active → `3s` idle → `5s` sleep), `45s` auto-pause, and `OFF / Static / 15m / 30m / 1h` Live Sleep Screen timer wakeups.

### Offline-First RSS Reader & Web Feed Manager
- **Zero-Idle-Wi-Fi Sync:** Connects to Wi-Fi via `NetworkBootTarget::RSS`, downloads RSS 2.0 / Atom feeds (with `<![CDATA[...]]>` support and automatic full-text extraction for the newest unread items), and **immediately turns Wi-Fi off**.
- **Smart Persistence:** Hash-based Read/Unread and Starred preservation across syncs, item merging, age-based auto-cleanup (`keep` days), and per-feed error status (`!`).
- **Readable Full Articles:** Fetches the newest unread article pages with a bounded 320 KiB response window, strips scripts/navigation/footer chrome, and caches up to 8 KiB of clean text per article as a sidecar; the feed cache keeps the short RSS summary as fallback.
- **Comfortable Reading:** `[ All Unread ]` virtual feed, 2-line wrapped titles, real reader fonts (`S / Reader / L / XL`), progress bar, per-article page memory, and Hold Select for an article-link **QR Code**.
- **Web Feed Manager (`http://<device-ip>/rss`):** Built into CrossInk's File Transfer web portal with add/edit/delete/reorder, starter catalog, and browser-side **OPML import/export**.

---

## Differences from Original CrossInk (`v2.0.0`)

- Built-in **Lexend Deca** bitmaps were removed from flash (~512 KB freed, leaving ~602 KB free in the OTA partition), and the default reader font was set to **Bitter**.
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
