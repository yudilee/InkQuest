# Changelog — CrossInk VN Fork (`vn-v2.0.0`)

**Base:** Original CrossInk `v2.0.0` (commit `2cdd6117`)  
**Branch:** `vn-v2.0.0`  
**Target Hardware:** Xteink X3 & X4 (ESP32-C3)  
**Firmware Binary:** `releases/firmware-x3-x4-vn-v2.0.0.bin` (`5,951,344` bytes / `602,256` bytes free in OTA partition)  
**SHA-256:** `7e8202f26266c7bab04bcd18d6d6fd9ae0fd3ac2e9f6a71a7eabd0a1893acaac`

---

## Changed (verification and release maintenance)

- **Release checksum corrected:** `releases/firmware-x3-x4-vn-v2.0.0.bin.sha256` now matches the released binary (`c411b73a…`).
- **Pack formats documented:** `VNPACK.md` now covers v1, v2, the v1 4-level grayscale plane layout, metadata extensions, and current save sidecars. The v2 writer docstring now matches its 72-byte header and 16/12-byte records.
- **Strict v2 compilation:** `cs2/cscc2.py --strict` exits nonzero if any source directive would be emitted as unsupported.
- **CI coverage:** the firmware workflow now runs the v2 host VM tests and a simulator VN smoke test (v1 grayscale, v2 choice, `*gosub_scene`, save and resume). The toolchain repository runs its own Python and fixture tests.
- **Simulator fixtures:** small deterministic `.vnpack` v1/v2 packs live in `test/vn/fixtures/`.
- **Test portability:** `test_question.py` now skips with a clear message when the external Ren'Py corpus is absent.

## Fixed

- **RSS sync progress now renders while syncing.** Wi-Fi completion no longer runs the whole sync inside the result callback before the RSS activity repaints. Sync is scheduled on the next loop, progress is rendered before each feed, and the full-text phase is named explicitly, replacing the apparent "Connecting Wi-Fi..." hang.
- **RSS full articles are actually cached in full.** Article pages are fetched with a bounded 320 KiB streaming write, parsed by a new `HtmlArticleExtractor` that skips scripts/styles/navigation/footer chrome, and saved as up to 8 KiB per-article sidecars. The newest five unread items per feed are enriched, header-only article requests use a reader User-Agent, and legacy 4 KiB truncated bodies are replaced when re-extracted.

- **RSS no longer triggers the TLS out-of-memory abort.** RSS/HTTPS downloads now use the ESP-IDF TLS transport (which reports allocation failure as an error) instead of the wolfSSL client whose response-header vectors could abort the C3 after Wi-Fi allocation. Device logs now include free-heap and largest-block values at sync start and before every feed.

- **RSS sync no longer treats an empty 200 response as a successful feed.** If a response contains no RSS/Atom items (for example an HTML page or a wrong URL), the reader reports `No RSS/Atom items`, keeps the previous article cache, and shows the error in the web feed manager instead of silently replacing the cache.
- **RSS feed downloads accept larger documents:** the XML cap is now 2 MiB (was 256 KiB), which many full-content feeds exceed. Transport failures are labelled (`HTTP/TLS error`, `HTTP 401/403`, `SD write error`, and so on) instead of only an `Err N` code.
- **Broken Starter Catalog entries replaced:** Kompas (403) and Detik (DNS failure) were removed; Antara News and Republika were added.
- **New simulator regression:** `scripts/test_rss_sync.py` serves a valid local feed and a 200 HTML page, then verifies the valid items are cached and the HTML response is rejected without an empty cache.

## Added Features

### 1. Visual Novel & Interactive Fiction Engine (`.vnpack` v1 & v2)
- **Ren'Py Streaming Engine (`VnReaderActivity` / `.vnpack` v1):**
  - Streaming 4-level grayscale backgrounds & sprites without full-file heap allocation, plus FAT32 cluster-walk seek optimization for large 500 MB+ packs.
  - Start Menu / Chapter Select, Gallery viewer, Auto-Skip, Quick-Save, rich-text formatting, nameplate styling, status bar, and periodic ghosting cleanup.
  - **12-Slot Save/Load UI** with scene capture thumbnails, snippet previews, overwrite confirmation, and persistent preferences.
- **ChoiceScript Engine (`VnReader2Activity` / `.vnpack` v2):**
  - Full ChoiceScript v2 VM (`CsVm`) supporting `*image`, `choicescript_stats` screen, percent expressions, dual-handle streaming (`HalSource2`), proportional image scaling, 1-tap front-button navigation, quick-save/auto-skip, and 12-slot delta saves with scene thumbnails.
- **CrossInk Integration:**
  - Opened `.vnpack` files register in the Home/Library carousel alongside EPUB/XTC books.
  - Proper deep sleep support inside both VN v1 and VN v2 readers.

### 2. E-Ink Virtual Aquarium (`FishPetActivity`)
- **Tamagotchi-style E-Ink Aquarium** accessible directly from the Home menu (`Fish Tank` with custom `UIIcon::Fish` icon) and dynamically sized for both **X3** and **X4** screens.
- **7-Tool Toolbar:** Feed, Clean, Filter/Decor (Castle, Treasure Chest, Both), Medicine, Play (pearl toy), Tank Light, and Sleep Screen.
- **Species, Growth & Scenery:**
  - Progression stages (Egg → Baby Fry → Goldfish / Guppy / Betta / Molly) with distinct markings and level scaling, plus community fish (LVL 2–5: Guppy, Molly, Pufferfish, Catfish) and algae crew (Shrimp & Snail).
  - Detailed tank scenery: aquarium hood, water shimmer, stippled sand, air stone bubbles, and aquatic plants (Vallisneria, Rotala, Java Moss).
- **Read-to-Earn Care Points:** Reading EPUB, XTC, or VN books awards `+2 Care` points toward aquarium progression, with anti-spam tool cooldowns and 5-minute clean-tank streak bonuses.
- **Battery Optimization & Live Sleep Screen:**
  - `FAST_REFRESH` partial updates for smooth animation (`HALF_REFRESH` only when cleaning), adaptive Eco refresh (`750 ms` active → `3s` idle → `5s` sleeping), `45s` auto-pause, and `80 ms` polling.
  - **Sleep Screen Modes:** `OFF` → `ON` (static) → `15m` → `30m` → `1h` **Live Sleep Screen** using ESP32-C3 `esp_sleep_enable_timer_wakeup` for ultra-fast headless refreshes during deep sleep.

### 3. Offline-First RSS Reader (`RssReaderActivity`) & Web Feed Manager
- **Offline Reading + Wi-Fi Sync & Auto-Disconnect:**
  - Connects to Wi-Fi via `WifiSelectionActivity` (using `NetworkBootTarget::RSS` silent reboot when heap is low), downloads and parses RSS 2.0 / Atom feeds into SD cache (`/.crosspoint/rss/`), optionally fetches full article text for short-summary feeds, and **immediately disconnects Wi-Fi (`WIFI_OFF`)**.
  - Streaming XML parser with proper `<![CDATA[...]]>` state machine and `htmlToPlainText` conversion.
  - Hash-based (`fnv1a64`) **Read/Unread & Starred preservation** across syncs, article merging, and age-based auto-cleanup (`keep` days, skipping starred items).
- **Device UI/UX:**
  - Dedicated `UIIcon::Rss` signal-waves icon on the Home menu.
  - **Feeds Screen:** Header with total unread & last sync age, `[ Sync All Feeds (Wi-Fi) ]`, `[ All Unread (X) ]`, filled unread pill badges, sync error indicator (`!`), and Hold Select to mark feed read.
  - **Articles Screen:** Rounded selection cards, 2-line wrapped titles, unread dot, source/date/`~Xm` read time, page indicator, `Left` to toggle Read/Unread, `Right` to Star.
  - **Article Reader:** Uses real reader fonts (`SETTINGS.getReaderFontId()`, including SD-card fonts) with `Confirm` cycling `S / Reader / L / XL`, progress bar, per-article page memory, `HALF_REFRESH` every 5 pages, Sync progress bar, and Hold Select for an article-link **QR Code**.
- **Web Feed Manager (`http://<device-ip>/rss` during File Transfer):**
  - Added **RSS Feeds** tab to the web portal (`base.html` + gzipped `RssPageHtml`).
  - Add, edit, delete, and reorder (`▲`/`▼`) feeds with per-feed options (`max`, `full`, `keep`), one-click **Starter Catalog**, browser-side **OPML import/export**, and JSON API (`GET/POST /api/rss/feeds`).

### 4. Platform & Reliability Fixes
- Wrapped IRAM-critical libc helpers (`IramSafeLibc`) and added IRAM libc audit checks to prevent flash-cache panics during SD/display operations.

---

## Removed or Changed from Original CrossInk (`v2.0.0`)

- **Built-in `Lexend Deca` Font Removed from Firmware Flash (~512 KB freed):**
  - Removed the compiled-in `lexenddeca_10/12/14/16` bitmap tables from `src/main.cpp` (raising free OTA flash from ~90 KB to ~602 KB).
  - Changed the default `fontFamily` in `CrossPointSettings.h` from `LEXENDDECA` to `BITTER` (built-in fallback for `LEXENDDECA_*_FONT_ID` also maps to Bitter if no SD font is installed).
  - Prepared SD-card `.cpfont` files (`sizes 8, 9, 10, 12, 14, 16, 18, 20`, all 4 styles) in `releases/sdcard_fonts/fonts/Lexend Deca/` so users can copy `/fonts/Lexend Deca/` onto their SD card and select **Lexend Deca** in Reader Settings.
- **Home Menu Entries:**
  - Added **Fish Tank** and **RSS Reader** to `HomeActivity` (alongside the existing `Plugins` menu, which remains untouched).
- **Web Portal Navigation:**
  - Added **RSS Feeds** (`/rss`) to the shared web portal navigation bar alongside Home, File Manager, Settings, and Fonts.
- **No original CrossInk `.cpp`/`.h` features or files were deleted** — all existing EPUB, XTC, TXT, OPDS, KOReader Sync, Plugins, WebDAV, and File Transfer features remain intact.
