# Changelog — CrossInk VN Fork (`vn-v2.0.0`)

**Base:** Original CrossInk `v2.0.0` (commit `2cdd6117`)  
**Branch:** `vn-v2.0.0`  
**Target Hardware:** Xteink X3 & X4 (ESP32-C3)  
**Firmware Binary:** `releases/firmware-x3-x4-vn-v2.0.0.bin` (`6,040,992` bytes / `512,608` bytes free in OTA partition)  
**SHA-256:** `8c064d8af5b28b616b7f2d68682c7bb00caed8a692b2832511916b003f27f598`

---

## v2.1.0-inkquest — Reading Badges, Special Blind-Box Eggs & Aquascape Presets

- **11 Reading Badges → Special Blind-Box Eggs (`FSH4`).** Harder milestones across books, pages, hours, and streaks award Special Blind-Box Eggs containing 11 exclusive freshwater rare items: **Angelfish**, **Kuhli Loach**, **Hillstream Loach**, **Bumblebee Goby**, **Glass Catfish**, **Axolotl**, **Baby Turtle**, **Marimo**, **Floating Lotus**, **Sunken Amphora**, and **Mini Torii Gate**. All 11 sprites are generated from 1-bit pixel-art source sheets via `scripts/gen_rare_sprites.py` into `FishPetRareSprites.h`.
- **Interactive `Badges & Rare` checklist & popup.** Shows live `cur/target` progress for locked badges, cursor selection with `Confirm` to toggle `[ON]`/`(off)` tank visibility, `Right` for a zoomed sprite preview card, a `BADGE UNLOCKED!` popup on tank entry, and a toolbar indicator dot when Special Eggs are waiting.
- **Aquascape Presets & Substrate Styles.** Tank Menu now offers `Preset` (`All / Custom`, `Zen Garden`, `Sunken Ruins`, `Natural`) and `Substrate` (`Classic Sand`, `Dark Gravel`, `River Pebbles`, `Zen White`). Opening extra Special Eggs after unlocking all 11 rares unlocks new substrates and awards `+10 Care`.
- **Rare life & E-Ink polish.** Improved landmark spacing and swim lanes, Baby Turtle surfacing bubbles, Hillstream Loach wall resting, Bumblebee Goby hops, Marimo pearling bubbles, sleep-screen rare decor honoring loadout toggles, automatic `HALF_REFRESH` de-ghost after closing heavy overlays, and a rotating daily reading goal inside `Tank info`.
- **Compatibility & reset.** Extended save format to 72-byte `FSH4` with seamless `FSH3`/`FSH2` migration. `Start Fresh` wipes all badges, rare unlocks, special eggs, hidden mask, and tank style bits.
- **Testing/build.** Host model and community tests pass; all 11 `scripts/test_fishpet.py` simulator cases pass (including new `case_badges_and_rares`). ESP32-C3 firmware image: `6,040,992` bytes (`512,608` bytes free in OTA); RAM `75,708 / 327,680` bytes (`23.1%`); IRAM libc audit passed.

## Virtual Aquarium — Tank Menu Extras & Ambient Life

- **Tank Menu extras.** Holding Confirm now also offers **Refresh screen (de-ghost)** and **Tank info**. De-ghost is an explicit manual HALF refresh; automatic tank and sleep-screen updates remain FAST-only. Tank info shows fish/stage, rank, care XP, roster/bonus counts, egg progress, age and sleep mode.
- **Ambient life.** Community fish dart toward falling food, Corydoras/Catfish forage toward waste, and healthy lit plants release pearling bubbles. Header, chooser and info spacing were tightened for the extra egg-progress row.
- **Testing/build.** Existing host and simulator regressions pass. Firmware image: `6,026,096` bytes (`527,504` bytes free in OTA); RAM `75,532 / 327,680` bytes.

## Virtual Aquarium — Configurable Egg Cadence & Tank Menu

- **Tank Menu cadence.** Holding Confirm in the tank opens a `Tank Menu` with `Egg cadence: every 3 / 5 / 10 books`. The choice saves immediately and re-checks reading milestones under the new cadence; the default remains 3.
- **Progress feedback.** The info row now shows `Next egg x/y` or `Eggs full`, together with a `Hold Confirm: Menu` hint. The Eggs badge and hatch reveal are unchanged.
- **Compatibility.** Cadence lives in the existing `eggFlags` bits, so the 64-byte `FSH3` size and magic stay unchanged. Old saves default to 3 books. Start Fresh clears egg progress but preserves the chosen cadence.
- **Testing/build.** Host tests cover cadence helpers, serialization, and 5/10-book awards. Simulator tests cover the long-press Tank Menu, selecting 5 books, and 5-book reading backfill. Firmware image: `6,026,096` bytes (`527,504` bytes free in OTA); RAM `75,532 / 327,680` bytes.

## Virtual Aquarium — Reading Mystery Eggs

- **Reading milestone reward.** Every **3 finished books** in the aggregated reading stats adds a Mystery Egg. On first activation, up to 3 eggs are backfilled for books already finished; up to 9 eggs can wait unopened. The Eggs toolbar slot (with a count badge) opens one manually and shows a hatch reveal.
- **Fixed-species blind box.** Each egg hatches one bonus individual of an already-unlocked, non-Betta tankmate species, at most one bonus per species. The random pool respects the Betta limit and rank unlocks; if no tankmate is unlocked yet, the egg waits. Once all eligible species have their bonus, the egg becomes a `+5 Care` treat.
- **Persistence and reset.** Egg state uses the trailing padding of the existing 64-byte `FSH3` record (last-books count, egg count, bonus mask, flags), so the save size and magic stay unchanged; older saves read the new bytes as zero. Start Fresh clears pending eggs and bonus tankmates and starts a new reading baseline. The bonus fish appear in both the live tank and sleep screen, and the Start Fresh confirmation now also resets eggs.
- **Testing/build.** Host tests cover reading awards/caps, serialization, egg tankmate selection, bonus roster counts, Betta exclusion, and extra formation slots. Simulator tests cover reading backfill, a random hatch, waiting at rank 1, Start Fresh reset, and the existing rank/sleep matrix. Firmware image: `6,021,632` bytes (`531,968` bytes free in OTA); RAM `75,532 / 327,680` bytes.

## Virtual Aquarium — Start Fresh Option

- **Fresh toolbar action.** Added a `Fresh` toolbar slot (egg-plus glyph) after Sleep. Confirm on Fresh opens the shared `Start Fresh?` prompt with **Cancel** selected by default; Down then Confirm chooses Start Fresh.
- **What it erases.** Confirming deletes `/.crosspoint/fishpet.dat`, resets growth, care, rank, tool XP, age, sleep mode and transient effects, then returns to the four-species starter chooser. Cancelling, or a save-delete failure, leaves the current tank intact and reports status. Exiting the chooser without picking a fish leaves no save.
- **Input safety and coverage.** A short input guard after the dialog closes prevents its closing Confirm release from reopening the prompt or auto-selecting a species. Simulator regressions cover Cancel, erase-and-exit, and erase-and-reselect (Guppy) with progress reset; the model test checks the Fresh tool name.
- **Testing/build.** Host model and community tests pass; the full Fish Tank simulator suite (including the new Start Fresh cases), VN and RSS simulator tests pass. Firmware image: `6,019,120` bytes (`534,480` bytes free in OTA); RAM `75,532 / 327,680` bytes.

## Virtual Aquarium — Flicker-Free Partial-Only Refresh

- **FAST_REFRESH only.** The Fish Tank interactive render loop now issues only partial `FAST_REFRESH` updates. Removed every `HALF_REFRESH` cleanup trigger: first entry, manual Clean, the 20-second auto-pause transition, the periodic every-20-fast-updates pass, and growth/rank celebration end. The 20-second battery-saving auto-pause still stops drawing after no input and any button resumes it, but it no longer flashes the panel.
- **Fish sleep screens too.** Entering the aquarium sleep screen and the 30m/1h live timer wakes now use `FAST_REFRESH` only instead of a HALF waveform on matching frames. The deliberate tradeoff is gradual e-ink ghosting in exchange for flicker-free animation; sleep-screen timer wakes still never write save state.
- **Testing/build.** Host tests and simulator regressions pass. Firmware build: `6,018,064` bytes (`535,536` bytes free in the OTA partition), RAM `75,532 / 327,680` bytes.

## Virtual Aquarium — Detailed Line-Art Sprite, Scenery & Effects Upgrade

- **Source-sheet 1-bit art pipeline.** Seven source sheets in `assets/fishpet/` are converted by `scripts/gen_fish_sprites.py` into byte-packed outline/fill masks at native 1× display scale: all eight fish species × five stages × two frames, dedicated bloated Pufferfish frames, nine plant species with two-frame sway, driftwood arch, dragon stone, slate cave, redrawn castle/chest, shrimp/snail crew, 28×28 toolbar icons, and a floating heart. Fish are 12–66 px wide across stages (Neon Tetra and Corydoras smaller); the high-resolution source sheets are never embedded in firmware.
- **Alive-tank polish.** Added four-phase water shimmer, staggered plant sway, chest bubbles, a Clean sparkle pass, a six-bubble Filter sweep, a floating Play heart, and Pufferfish bloat (periodic, proximity-startled, or after Clean/Filter/Play) with dedicated puffed sprites. The Sleep tool now clears all transient effect frames so the tank cannot keep animating care effects while asleep. Active animation cadence remains **900 ms**.
- **Generator and dependencies.** `scripts/gen_fish_sprites.py` now also uses NumPy and SciPy, added to `scripts/requirements.txt`; regenerated headers must be clang-format cleaned (they are formatted in this release). Preview sheets are `docs/screenshots/fishpet_growth_stages.png`, `fishpet_decor_icons.png`, and `fishpet_scenery_puffer.png`.
- **Testing.** Host model and community tests, Fish Tank simulator regression, VN simulator smoke, RSS sync simulator, and the root toolchain tests pass. Firmware build: `6,018,160` bytes (`535,440` bytes free in the OTA partition), RAM `75,532 / 327,680` bytes.

## Virtual Aquarium — Community, Schooling & Scenery Expansion

- **Ranks 6–8 and new fish species.** Tank ranks now extend to 8 at care thresholds 25/65/120/200/240/320/420 (rank is derived from care, so no save migration). Rank 6 adds a fixed **Neon Tetra school of three**, rank 7 adds a **Corydoras pair**, and rank 8 adds a **Betta tankmate** (plus the slate cave) only when the main fish is not already a Betta. The starter chooser remains Goldfish/Guppy/Betta/Molly; tankmates are independent fixed-species groups, never evolution.
- **Species behavior.** `FishPetCommunity` builds the rank roster and drives per-species depth bands and speeds. Neon Tetra schools share one leader/formation and dart through mid-water; Corydoras crawl the sand as a pair and, once per minute from group birth, rise together to the surface for a few seconds and return; Betta is hard-capped at one per tank, keeps a solitary patrol, and uses an enlarged flare frame. The Betta invariant is enforced in roster construction (and roster sync repairs duplicates), so a second Betta is never drawn or saved.
- **Art refresh.** All eight species now have five-stage 1-bit sprites. Existing fish gained gill/pectoral accents and a Betta flare frame; Neon Tetra and Corydoras have slimmer/full-bodied species-specific grids and animation. Every fish gets a subtle one-pixel idle body bob. The regenerated sheet is `docs/screenshots/fishpet_growth_stages.png`.
- **More plants and hardscape.** Rank-based scenery now adds Anubias Nana (rank 2), Amazon Sword (3), Java Fern on a driftwood arch (4), Dwarf Hairgrass (5), Hornwort (6), Cryptocoryne and dragon stone (7), and a slate cave (8), alongside the existing Castle/Chest milestones, Vallisneria, Rotala, Java Moss, and shrimp/snail crew. Live tank and sleep screen share the same `FishPetScene` rendering; live sleep wakes also render the community roster without writing state.
- **Progression UI.** When growth is maxed, the info line now shows `Rank · XP / next rank threshold · Next unlock` through rank 8 (`Next: Neon Tetra`, `Next: Corydoras`, `Next: Betta`/`Slate Cave`, then `Tank complete`); rank-unlock messages announce new schools and the one-Betta rule. FSH3 keeps new species IDs 6–7 and clamps seenRank to 8; `fishpet.dat` remains 64 bytes.
- **Testing.** Added `test/fishpet/test_fishpet_community.cpp` covering roster progression, species profiles, Betta invariant, school formations, and the Corydoras surface cycle. `scripts/test_fishpet.py` now renders ranks 1–8, checks rank 6–8 unlock saves, and tests high-rank sleep screens. Firmware build: `5,976,048` bytes, `577,552` bytes free in the OTA partition, RAM `75,532 / 327,680` bytes.

## Virtual Aquarium — Fixed-Species Growth Revamp

- **No cross-species evolution.** A chosen starter species (Goldfish, Guppy, Betta, or Molly) stays that species for life and grows through **Egg → Fry → Juvenile → Adult → Elder**. Old `FSH2` saves map their old stage to a fixed species (stage 2→Goldfish, 3→Guppy, 4→Betta, 5→Molly); old Egg/Fry saves show a one-time species chooser.
- **Dedicated stage art set.** Every species has five-stage (Egg, Fry, Juvenile, Adult, Elder) 1-bit sprites as outline+fill masks, with two animation frames, species-specific egg patterns, fins, markings, and elder ornamentation. Tankmates (Guppy, Molly, Pufferfish, Catfish) share the tank's growth tier; all sprites are drawn with horizontal run blits instead of per-pixel fills.
- **Tank rank milestones replace the hidden Filter decor cycle.** Rank 2 unlocks the castle, rank 3 the chest, rank 4 both decor pieces, and rank 5 the extra plant arrangement; tankmates unlock with the same ranks (Guppy 2, Molly 3, Pufferfish 4, Catfish 5).
- **Unified care model.** Reading awards +2 care. Tools grant +1 XP only when effective, once per 30 minutes per tool, with a daily cap of 8 XP; the 5-minute idle clean streak is removed. Live and offline time now use the same hunger/happy/algae/waste/sickness rules, with age fallback through Juvenile only. A 7-day offline cap is preserved.
- **Clear growth/rank feedback.** The tank header shows `Species | Stage` and a five-pip growth indicator; the info rows show `Rank · XP / next threshold · Next stage` and `Tool XP · Age · Sleep`. Growth and rank changes trigger a four-frame sparkle celebration and a final `HALF_REFRESH` cleanup, including growth earned while reading outside the tank (tracked by persisted seen-growth/seen-rank fields).
- **Sleep-screen and UI changes.** Sleep-screen modes are `OFF → Static → 30m → 1h`; old 15m saves migrate to 30m, and 30m/1h remain. The sleep screen and interactive tank now share one responsive layout (`X3` and `X4`) and environment renderer, draw the same fixed-species stage sprites, and never write state on timer wakes. Runs of six live wakes use a `HALF_REFRESH` ghost cleanup.
- **Battery/refresh profile.** Active `900ms` steps for 8s after input, `4s` idle steps, `10s` sleeping steps, `20s` auto-pause with a cleanup half-refresh, and adaptive input polling (`80ms` active, `250ms` paused/sleeping). First frame, manual Clean, pause transition, every 20 fast updates, and post-celebration schedule `HALF_REFRESH`; the rest use `FAST_REFRESH`.
- **Testing.** New host model tests cover growth/rank thresholds, fixed-species invariance, decay/sickness, elapsed-time caps and clock rollback, tool actions, cooldowns/daily cap, and FSH2→FSH3 migration. A new simulator script covers the chooser, feed/cooldown, legacy migration, and rendering every starter species and growth stage including rank 2–5 tankmates. The generated sprite sheet is documented at `docs/screenshots/fishpet_growth_stages.png`.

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
- **7-Tool Toolbar:** Feed, Clean, Filter, Medicine, Play (pearl toy), Tank Light, and Sleep Screen.
- **Fixed-Species Growth & Scenery:**
  - Choose one starter species (Goldfish, Guppy, Betta, Molly); it stays that species through Egg → Fry → Juvenile → Adult → Elder, with dedicated 1-bit stage sprites, species-specific eggs/fins/markings, and two-frame animation.
  - Community species (fixed) unlock at tank ranks 2–5 (Guppy, Molly, Pufferfish, Catfish) and share the tank's growth tier. Rank milestones also unlock the Castle, Chest, both, and extra plants; shrimp/snail crew and Vallisneria, Rotala and Java Moss remain.
  - Detailed tank scenery: aquarium hood, water shimmer, stippled sand, bubbles, and rank-driven decor.
- **Read-to-Earn & Unified Care:** Reading EPUB, XTC, or VN books awards `+2 Care`; tools award `+1 XP` only when effective, once per 30 min per tool, capped at 8 XP/day. Live and offline decay use one shared model with hunger/happy/algae/waste/sickness thresholds, age fallback through Juvenile, and a 7-day offline cap.
- **Battery Optimization & Sleep Screen:**
  - Run-length-blitted stage sprites; `FAST_REFRESH` partial updates with `HALF_REFRESH` on first frame, manual Clean, pause, growth/rank celebration end, and every 20 fast updates; adaptive Eco cadence (`900 ms` active → `4s` idle → `10s` sleeping), `20s` auto-pause, and adaptive polling (`80 ms` active, `250 ms` paused/sleeping).
  - **Sleep Screen Modes:** `OFF` → `Static` → `30m` → `1h` **Live Sleep Screen** using ESP32-C3 `esp_sleep_enable_timer_wakeup` for ultra-fast headless refreshes during deep sleep. Sleep-screen timer wakes do not write state; the interactive and sleep views share the responsive layout/environment renderer.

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
  - Removed the compiled-in `lexenddeca_10/12/14/16` bitmap tables from `src/main.cpp` (raising free OTA flash from ~90 KB to ~577 KB).
  - Changed the default `fontFamily` in `CrossPointSettings.h` from `LEXENDDECA` to `BITTER` (built-in fallback for `LEXENDDECA_*_FONT_ID` also maps to Bitter if no SD font is installed).
  - Prepared SD-card `.cpfont` files (`sizes 8, 9, 10, 12, 14, 16, 18, 20`, all 4 styles) in `releases/sdcard_fonts/fonts/Lexend Deca/` so users can copy `/fonts/Lexend Deca/` onto their SD card and select **Lexend Deca** in Reader Settings.
- **Home Menu Entries:**
  - Added **Fish Tank** and **RSS Reader** to `HomeActivity` (alongside the existing `Plugins` menu, which remains untouched).
- **Web Portal Navigation:**
  - Added **RSS Feeds** (`/rss`) to the shared web portal navigation bar alongside Home, File Manager, Settings, and Fonts.
- **No original CrossInk `.cpp`/`.h` features or files were deleted** — all existing EPUB, XTC, TXT, OPDS, KOReader Sync, Plugins, WebDAV, and File Transfer features remain intact.
