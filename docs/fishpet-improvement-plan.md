# Fish Tank / Virtual Aquarium — Gameplay & Device-Profile Plan

**Status:** implemented in this checkout, including the rank 6–8 community,
schooling/Corydoras/Betta behavior, plant/hardscape expansion, and the
source-sheet 1× line-art sprite/scenery upgrade (redrawn fish, plants,
hardscape, crew, toolbar icons, bloated Pufferfish frames, and tank effects),
the flicker-free FAST-only refresh policy, the Start Fresh reset option, and the
reading-reward Mystery Eggs, configurable egg cadence/progress, and the Tank Menu extras/ambient
life. Save format is still `FSH3` (with `FSH2` migration); host model/community tests
live in `test/fishpet/` and the simulator regression is
`scripts/test_fishpet.py`.

**Product rule:** a fish keeps its species for life. Care/reading advances
growth stages within that species and raises the tank rank for unlocking
tankmates and decor; it never turns one species into another.

**Scope:** `FishPetActivity`, `FishPetReward.h`, `FishPetSprites.h`,
`FishPetScenerySprites.h`, the sleep-screen integration in `main.cpp` /
`SleepActivity`, the source sheets in `assets/fishpet/`, and save compatibility
for `/.crosspoint/fishpet.dat`.

**Assumption:** "optimize the device profile" means fitting the feature to the
X3/X4 target profile: ESP32-C3 (no PSRAM, ~380 KB RAM), 528×792 (X3) and
480×800 (X4) portrait screens, e-ink refresh and ghosting limits, button input,
SD-card wear, and battery/deep-sleep behavior. Layout should be derived from the
runtime screen geometry rather than hardcoded to one board.

---

## 1. What the current implementation does

### 1.1 Gameplay findings

- **Molly (stage 5) is unreachable.** `checkEvolution()` only transitions
  `0 → 1 → 2 → 3/4`; it never assigns stage 5
  ([FishPetActivity.cpp:139](../src/activities/plugins/FishPetActivity.cpp#L139-L151)).
  The header and README advertise Molly.
- **Two progression ladders disagree.** Main-fish form comes from `pet_.stage`
  (care thresholds 5 / 25 / 100, with age fallbacks), while companion unlocks
  use `levelForCare()` (care thresholds 25 / 65 / 120 / 200 in
  [FishPetReward.h:20](../src/activities/plugins/FishPetReward.h#L20-L27)).
  Care 100 can yield a Guppy/Betta while still being level 3, and age alone can
  evolve the fish without care.
- **Care points are farmable.** Feed, Clean, Filter, Medicine, and Play each add
  care points on every valid press, with no cooldown or daily limit
  ([FishPetActivity.cpp:155](../src/activities/plugins/FishPetActivity.cpp#L155-L241)).
  Reading currently awards only 2 care points once per book exit.
- **Filter has two unrelated jobs.** It reduces algae and cycles decor; at
  level 3+ both decor pieces are always drawn, so the cycle becomes invisible
  ([FishPetActivity.cpp:187](../src/activities/plugins/FishPetActivity.cpp#L187-L196)
  and rendering conditions around
  [line 619](../src/activities/plugins/FishPetActivity.cpp#L619-L629)).
- **Health feedback is thin.** Waste only speeds algae growth; happiness does
  not contribute to sickness; hunger/algae alerting is split between the live
  loop and the offline calculation. There is no visible next-growth/rank goal.
- **The sleep screen shows stale state.** `renderSleepScreen()` reads the saved
  file directly and does not apply elapsed decay/growth for display; the live
  timer wake also writes the 28-byte save just to advance an animation frame
  ([FishPetReward.h:104](../src/activities/plugins/FishPetReward.h#L104-L164)).
- **No automated tests cover the aquarium.** There is no model test or
  simulator smoke test for aquariums/sleep screens.

### 1.2 Device-profile findings

- **X4-only geometry leaks into the model.** The activity defines
  `kTankW = 448` ([FishPetActivity.cpp:19](../src/activities/plugins/FishPetActivity.cpp#L19-L26)),
  but `render()` computes `tankW = W - 32`, which is 496 on the 528-wide X3
  ([line 497](../src/activities/plugins/FishPetActivity.cpp#L497-L505)).
  Fish, shrimp, snail, food/toy bounds, and some decor positions still use the
  fixed 448-wide tank, so X3 leaves the right ~48 px unused and decor/plants do
  not line up with the movement bounds. Bottom bars/info use fixed `y = 586`
  and `y = 646`; X3 is 8 px shorter than X4. The sleep-screen renderer has its
  own separate fixed layout (`ty = 80`, `th = 560`).
- **Sprite drawing is per-pixel work.** `drawSprite()` calls `fillRect()` for
  every set bit, and outlined sprites perform two passes
  ([FishPetSprites.h](../src/activities/plugins/FishPetSprites.h#L9-L29)). The
  scene redraws water dots, sand dots, plants, algae, bubbles, fish, and decor
  every update. `fastRefreshes_` is only a first-frame flag, not a ghosting
  counter; after the first frame, only the Clean tool forces `HALF_REFRESH`.
  There is no periodic ghost cleanup for normal fast updates.
- **Idle refresh cost is higher than necessary.** Active animation runs at
  750 ms for 12 s after input, then at 3 s until Eco Pause at 45 s; sleeping
  (Sleep Screen enabled) updates at 5 s. The input poll is always 80 ms
  ([FishPetActivity.cpp:282](../src/activities/plugins/FishPetActivity.cpp#L282-L300),
  [FishPetActivity.h:19](../src/activities/plugins/FishPetActivity.h#L19)).
  That can produce many full-frame e-ink updates while the user is not
  interacting.
- **SD writes are not debounced.** Every tool press calls `saveState()`
  ([FishPetActivity.cpp:240](../src/activities/plugins/FishPetActivity.cpp#L240-L243));
  the live sleep timer wake rewrites the save for the animation frame; reader
  exits write care state. A live sleep screen at 15 minutes therefore wakes,
  redraws the full tank, writes the state file, and returns to deep sleep
  96 times/day.
- **Text-only fluid layout risk.** The tank itself is responsive, but the
  surrounding chrome and the sleep-screen scene are not derived from one shared
  layout model, so X3/X4 differences are easy to reintroduce.

---

## 2. Design principles

1. **Preserve the existing feature identity:** a Tamagotchi aquarium that
   rewards reading, with seven care tools plus a Fresh reset action, community
   fish, decor, and an optional sleep-screen aquarium.
2. **Device first:** no full-screen secondary framebuffer, no large heap
   allocations in `loop()`/`render()`, no new fonts/assets unless a later
   profiling step justifies them.
3. **One source of truth:** one progression model, one save format, and one
   shared scene/layout renderer for the live activity and sleep screen.
4. **Care actions matter, but reading remains the progression driver.** Tools
   keep the tank healthy; reading supplies the meaningful care XP.
5. **No hidden cost on battery or SD card:** stop animating when paused, avoid
   per-tap saves, and avoid wake-time saves when only the animation frame
   changed.
6. **Layout from runtime geometry:** derive all rectangles from screen width,
   height, and safe insets; X3 and X4 are the test matrix.
7. **Species never morph:** growth is a life-stage/size change of the same
   species. Other species appear only as newly added tankmates.

---

## 3. Proposed gameplay model

### 3.1 Fixed species, growth, and tank rank (recommended)

Treat **species**, **growth**, and **tank rank** as separate concepts instead of
turning `stage` into a sequence of different animals:

- **Species is fixed for life:** Goldfish, Guppy, Betta, or Molly. It is chosen
  once when the tank is created (recommended one-time chooser before the egg
  hatches). The fish never changes species afterward.
- **Growth is within that species:** `Egg → Fry → Juvenile → Adult → Elder`.
  Only the size/visual maturity and behavior change; the species stays the
  same.
- **Tank rank** is the progression level used for unlocking independent,
  fixed-species tankmates and decor. It is derived from the same care-XP value,
  so there is no second disagreeing ladder.

| Care XP | Growth of the same species | Tank rank | Tank unlock |
|---:|---|---:|---|
| 0–4 | Egg | 1 | — |
| 5–24 | Fry (species-specific tiny) | 1 | — |
| 25–64 | Juvenile (species sprite, small) | 2 | Guppy tankmate |
| 65–119 | Adult (species sprite) | 3 | Molly tankmate |
| 120–199 | Elder | 4 | Pufferfish tankmate |
| 200+ | Elder (max) | 5 | Catfish tankmate |

- Use a **dedicated species-and-stage sprite set** so the fish is recognizable
  as the same species from egg to elder. No cross-species sprite swap; species
  identity is visible from the first egg/fry frame (see 3.1.1).
- **No Guppy/Betta branch and no Goldfish → Guppy/Betta → Molly path.** A
  Guppy is always a Guppy; a Betta is always a Betta. The only new fish are
  separately unlocked tankmates (Guppy, Molly, Pufferfish, Catfish) that join
  the tank as their own fixed-species individuals. If the chosen main species
  matches an unlock, that tankmate is simply a second individual of the same
  species.
- Age remains a small safety net through Juvenile (hatch at ~5 min, Juvenile by
  ~2 h) so an untouched tank does not remain an egg forever. Adult and Elder
  require care XP, keeping reading as the progression driver.
- Under this model, Molly no longer needs a stage-5 morph: Molly is a fixed
  species available from the starter chooser or as the rank-3 tankmate.
- Existing FSH2 saves migrate by preserving their current animal: stage 2 →
  Goldfish, stage 3 → Guppy, stage 4 → Betta, stage 5 → Molly. Carry over the
  care total and derive growth/rank without regressing an already-adult fish.
  Old Egg/Fry saves have no encoded species; prompt once or default to Goldfish
  (decision below).
- The UI/docs should say **Grow / Matured / Rank** rather than "Evolve" so the
  fixed-species rule is clear.

### 3.1.1 Growth-stage art direction (pretty + immediately distinguishable)

> Historical planning note: the first implementation used hand-authored 2×
> pixel grids. The shipped art now uses source sheets converted to native 1×
> packed masks; see section 7 item 8 for the current scope and sizes.

The goal is for a player to identify **both species and growth stage** at a
glance, using 1-bit e-ink art in the same monochrome scene.

**Silhouette scale ladder (display pixels, 2× pixel scale):**

| Stage | Sprite grid | Display size | Signature |
|---|---:|---:|---|
| Egg | 12×16 | 24×32 | Species-patterned egg: plain/rust-dot (Goldfish), spot clusters (Guppy), striped band (Betta), bar marks (Molly); glint and one wobble frame |
| Fry | 12×8 | 24×16 | Oversized head/eye, tiny body and tail; a species-specific tail/pattern cue; two-frame wiggle |
| Juvenile | 16×12 | 32×24 | Rounder, shorter fins, less ornament; species body shape already clear |
| Adult | 24×18 | 48×36 | Full species silhouette and characteristic fins; two-frame idle tail/fin motion |
| Elder | 28×20 | 56×40 | Larger, more elaborate fins/veils and denser species pattern; calmer movement, optional trailing bubbles |

**Species motifs (monochrome-safe):**
- **Goldfish:** round body, large fan tail, scale dithering; fins grow each stage.
- **Guppy:** slim body, large fan tail with dot/ray markings; the tail fan becomes
  the main adult/elder signature.
- **Betta:** flowing veil dorsal/anal/tail fins; Adult is elegant, Elder has the
  most elaborate veil and a slow flare pose.
- **Molly:** plump body with three bold vertical bars; Elder adds dither scales
  and heavier bar accents.

**Art rules for this device profile:**
- Stay 1-bit; use `2×` grid cells (every sprite pixel is a 2×2 display block), so
  linework/fin details survive FAST refresh and ghosting better than 1px detail.
- Use black outline + white body + black internal markings (the existing
  fill/outline pattern); use ordered dither only inside larger fins/scales.
- Keep the silhouette recognizable even if all interior detail ghosted: stage
  changes must be obvious from size and outline alone.
- Two frames per stage/species for idle motion; stage-up gets a short 4-frame
  sparkle/bubble celebration (one-time, then normal cadence).
- Store the art in flash (`uint32_t` row masks), not RAM. A full
  species/stage/frame set (outline + fill masks) is expected to be only a few
  KB (roughly 4–8 KB including code); still verify with
  `check_firmware_size.py`. Flash is much less constrained than RAM here, so
  prioritize clear silhouettes before cutting frames.

**Motion by stage:**
- Fry: quick, slightly erratic darts in short bursts.
- Juvenile: playful, frequent direction changes.
- Adult: steady, graceful tank patrol.
- Elder: slow, deliberate gliding; may rest near the castle/plants and release a
  small bubble trail.
- Species can vary the tail-beat rhythm and preferred depth (Goldfish mid-water,
  Guppy upper-mid, Betta mid-water with flare, Molly lower-mid).
- Movement bounce limits, food/toy target points, and plant/decor avoidance use
  the **current stage's sprite footprint** (for example, Elder is 56×40) rather
  than the old fixed 48px fish bounds.

**In-scene stage communication:**
- Header becomes `Species · Stage` (e.g. `Goldfish · Juvenile`), with Tank Rank
  shown separately.
- Add a small 5-pip growth indicator (filled pips = current stage) near the
  header/footer, plus `Next: Adult at 65 XP`.
- On stage-up, play the sparkle/bubble frames, show `Grew into Juvenile!`, then
  schedule one HALF refresh to leave a clean base.

### 3.2 XP sources and anti-farming

- Keep **+2 care XP per completed reading session** (optionally gate on actual
  reading activity, e.g. at least one page turn or a short dwell time, so
  opening/closing a book does not farm XP).
- Give tool XP only for the first successful care action per tool per cooldown
  (suggested: 30 minutes coverage separate per tool), and cap tool XP to a
  daily total (suggested: 8 XP/day).
- Tools still change stats instantly when off cooldown; they simply show
  `+XP in 12m` instead of awarding more XP. This keeps the toy responsive
  without letting a handful of button presses outperform reading.
- Show a compact XP/next-goal indicator in the footer (e.g.
  `LVL 3 · 42/65 XP` or `Next: Adult at 65 XP`) so the player can see growth
  and rank progress.

### 3.3 Tool semantics

| Tool | Effect | XP rule | Notes |
|---|---|---|---|
| Feed | `hunger +25`, `happy +5`, one waste spot after a fed cycle | Once per 30 min, daily cap | Block overfeeding with clear status |
| Clean | Clears waste, reduces algae by 35 | Once per 30 min | Forces a quality pass; keep manual ghost cleanup |
| Filter | Reduces algae by 25, bubbles/filter animation | Once per 30 min | **Stop changing decor** |
| Medicine | Cures sickness, `happy +20` | Only when it actually cures | No XP if healthy |
| Play | `happy +20`, `hunger -3`, pearl toy/heart motion | Once per 30 min | Does not push care if already maxed |
| Light | Day/night toggle | None | Pure cosmetic |
| Sleep | Cycles sleep-screen mode | None | No XP |

- **Decor becomes milestone content** rather than a hidden Filter side effect:
  Castle unlocks at level 2, Treasure Chest at level 3, both at level 4+, with
  level 5 adding a small extra plant/moss arrangement. If manual decor choice
  is still wanted, add an explicit secondary action later; do not overload
  Filter.
- Sickness rule becomes consistent: sick when `algae >= 80`, `hunger <= 10`, or
  `happy <= 10` (the offline and live paths must use the same thresholds).
  Waste increases algae growth and slightly lowers happiness until cleaned.
- Keep the existing fox/sleep/sickness/indicator visuals; add clear reaction
  animations for feeding, curing, and level-up.
- Format age above 60 minutes as `Xh` / `Xd`, not a raw minute count.
- **No pending timers/cooldowns that force a redraw:** cooldowns affect XP only
  and are evaluated when the user acts or when a periodic frame happens anyway.

### 3.4 A simple daily loop

1. Feed when hungry (and let the fish chase the food).
2. Play until happy is healthy.
3. Clean waste; filter algae when it builds.
4. Read a book to earn the main care XP.
5. Leave it asleep in the static aquarium sleep screen.

Reading raises the fish through its own growth stages and raises tank rank;
other species arrive as independent tankmates, never as a transformation of the
main fish.

This gives the player a reason to return without making the tank a chore or
turning tool buttons into an XP slot machine.

---

## 4. Device-profile optimization plan

### 4.1 Shared layout and scene renderer

Create an `AquariumLayout` computed once from the runtime dimensions:

- Safe top inset (status bar), outer margin, tank rectangle, inner tank,
  toolbar strip, water rectangle, sand line, footer/status area, hints.
- Use the same layout for `FishPetActivity::render()` and
  `fishpet::renderSleepScreen()`.
- Feed the layout bounds into all movement/bounce limits, decor placement,
  plants, grass, shrimp, snail, food, and toy positions. On X3 the full 496 px
  tank width should be used; no fixed 448 px model constants.
- Test layout results explicitly for `528×792` and `480×800`, including the
  bottom info/hints row. Keep portrait only.

### 4.2 Rendering work reduction

1. Replace the per-pixel `drawSprite()` path with a 1-bit sprite blitter that
   writes row runs directly and handles fill + outline in one pass (or a
   precomputed mask pair). Avoid per-pixel `fillRect()` calls and heap use.
2. Keep the full framebuffer as the only screen buffer. Do not allocate a
   second 48 KiB layer on the C3.
3. If profiling still shows heavy CPU, cache static background layers:
   - first choice: a compact static-scene bitmap in flash/SD generated on
     state changes (level, decor unlock, light, algae), blitted per frame;
   - only if both X3/X4 panel paths support it safely, evaluate byte-aligned
     window updates for the water animation. Treat this as an optional spike,
     not a committed requirement.
4. Drive ghost management with a real FAST-update counter:
   - first frame / Back to activity / Clean → `HALF_REFRESH`;
   - after a configurable budget (e.g. 24 FAST updates) schedule the next
     `HALF_REFRESH` during an idle/pause transition so it does not delay input;
   - do not force a full HALF refresh every few seconds during interaction.

### 4.3 Adaptive cadence and input polling

| State | Suggested update cadence | Input poll |
|---|---|---|
| Active interaction/food/toy/heart (first ~8 s) | ~900 ms | 80 ms |
| Idle, before pause (~8–20 s) | one or two 4 s frames | 120 ms |
| Paused (>20 s without input) | **no redraw** | 250 ms |
| Sleep-screen enabled inside activity | ~10 s | 250 ms |

- Shorten Eco Pause from 45 s to ~20 s; the current 3 s animation for 33 s
  after the interaction ends is the main unnecessary refresh cost.
- Make `inputPollDelayMs()` dynamic based on the current activity state rather
  than a constant. The base `Activity` default is 10 ms; 250 ms is still
  responsive for button release detection and much cheaper than 80 ms.
- In paused state, do not call `requestUpdate()`; resume on any key.

### 4.4 Sleep-screen profile

- Keep **Static** sleep screen as the default. Live refresh options should be
  **30 min** and **1 h**; drop 15 min from new UI choices (or keep it as an
  explicit legacy/advanced choice — see decisions below).
- Derive the sleep animation frame from the wall clock/wake index instead of
  incrementing and writing `buf[11]` on every timer wake. A live sleep wake
  should render only; it should not write the SD state file just for animation.
- Apply elapsed decay/growth **for display only** while rendering the sleep
  screen, using `lastSavedSec` and the current clock. Do not persist on a timer
  wake; the next normal open/exit saves the decayed state.
- Use the shared scene renderer with `showToolbar=false`, `showStats=false`, and
  the sleep footer. No duplicated geometry.
- If a live wake is still needed, use the minimum full-screen work: initialize
  display/fonts, draw, one refresh, deep sleep. Avoid loading extra assets.
- Sleep timer wake remains unchanged for static mode (no timer).

### 4.5 Save strategy and compatibility

- Introduce **FSH3** save format, while **reading FSH2** and migrating it on
  first load. Keep existing stage/care/algae values.
- Store new fields needed by the model: fixed `species`, separate `growth`
  stage, per-tool last-award timestamps, daily tool-XP count/date, and any
  version/metadata needed for deterministic offline decay. Tank rank is derived
  from care XP and does not need its own persisted copy.
- Centralize the format in one shared aquarium state module used by:
  `FishPetActivity`, `fishpet::awardCare()`, and `fishpet::renderSleepScreen()`.
- Add a dirty flag plus debounced save:
  - schedule a save ~30–60 s after state changes;
  - force save on Back/exit, sleep/power transition, and important milestones
    (growth/rank milestone, reading session award);
  - never write on paused idle frames or sleep-screen timer animation.
- Keep the award path safe if state is read between activities; `awardCare`
  still performs a read-modify-write but at most once per reading session.

---

## 5. Verification plan

### Unit/host tests (new)

Create a host-testable aquarium model (no renderer dependency) and test:

- growth/rank boundaries: 0/4/5/24/25/64/65/119/120/199/200 XP;
- species invariance: no care/age/tool/neglect path changes the species;
- tankmate unlocks at ranks 2–5 are independent fixed-species additions;
- offline decay over 1 h, 1 day, 7 days, clock rollback/invalid clock;
- tool XP cooldowns, daily cap, no award when action is a no-op;
- sickness thresholds and medical cure;
- FSH2 → FSH3 migration, corrupted magic/short file/version fallback;
- sleep-screen state derivation without file writes.

### Simulator tests

- **Layout:** assert the computed tank/toolbar/stats/hints rectangles fit inside
  both 480×800 and 528×792 with no overlap or off-screen coordinates.
- **Input:** scripted tool sequence verifies effects, cooldowns, XP cap,
  growth/rank status, fixed species, and persistence after exit/re-entry.
- **Profile cadence:** with a fake clock, verify no redraw requests during
  paused state, correct active/idle/pause transitions, and correct
  HALF/FAST update schedule.
- **Sleep:** verify static and live sleep render paths use the shared layout;
  verify a simulated timer wake does not write the save file when only the
  animation frame changed.
- **Visual:** render both screen profiles and inspect output (and/or image
  snapshots in CI) for clipped decor, fish bounds, and bottom-row overlap.
- **Stage art matrix:** render a contact sheet of all 4 species × 5 growth
  stages × both animation frames at X3 and X4 scale; verify silhouette
  separation, no clipped fins, and that each stage reads clearly at 1-bit.
  Include a flash-size check for the sprite tables.

### Device verification

- On real X3 and X4: measure max render time, heap free/maxAlloc, e-ink refresh
  count per 60 s active and idle, and SD bytes written per 10 min session.
- Check ghosting after long active sessions before/after the ghosting budget.
- Verify deep-sleep live wake behavior, wake battery impact, and button
  responsiveness with the dynamic poll interval.
- Sanity-check other firmware profiles for compile/bounds via the runtime
  geometry layout; keep X3/X4 as the primary test targets.

---

## 6. Implementation order and approximate effort

| Phase | Work | Outcome |
|---|---|---|
| 0 | Baseline instrumentation + host/simulator test stubs | Numbers for render time, updates/min, SD writes; current failures captured |
| 1 | State/model extraction, save migration FSH2→FSH3, fixed species + separate growth/rank tables, X3/X4 layout | Species never morph; growth/rank and X3 geometry correct; model tests |
| 2 | Tool cooldowns/XP cap, health rules, decor milestones, stage sprite set + motion profiles, growth celebration, XP/next-growth UI, age formatting | Farm-resistant, clear, visually distinct growth gameplay |
| 3 | Adaptive cadence/poll/pause, debounced saves, sleep-screen no-write animation and shared renderer | Battery/SD/e-ink profile improvements |
| 4 | Bitwise sprite blitter, ghosting counter, optional static-layer cache; optional window-update spike | Lower CPU/draw calls; controlled ghosting |
| 5 | Full simulator/device verification, docs/changelog update | Release-ready behavior and evidence |

Most of the benefit comes from phases 0–3; phase 4 is performance hardening
after measurement. No new full-screen RAM buffer or new font assets should be
introduced.

---

## 7. Implemented decisions

1. **Fixed-species growth:** growth thresholds remain care 5/25/65/120
   (Egg→Fry→Juvenile→Adult→Elder); age fallback only reaches Juvenile. Tank
   ranks now run 1–8 at care 25/65/120/200/240/320/420. Rank is derived from
   care, so existing saves gain the new ranks without a format migration.
2. **Starter species:** a new tank chooses once from Goldfish/Guppy/Betta/Molly;
   the chosen species is fixed for the fish's life. Tankmates are independent
   fixed-species community groups. Neon Tetra and Corydoras are tankmate species
   only, not new starters.
3. **Old saves without a species:** `FSH2` stage 2–5 maps to
   Goldfish/Guppy/Betta/Molly; old Egg/Fry saves prompt once for a species. Old
   `FSH2` timing modes map 15m/30m→30m and 1h→1h; old free-running frame is
   ignored. FSH3 keeps species IDs 6–7 and seenRank up to 8, clamped on load.
4. **Tool XP:** each effective care tool awards +1 XP, once per 30 minutes per
   tool, with an 8-XP daily cap. Reading remains +2 care per session. The
   5-minute idle clean streak is removed. Growth/rank earned while reading is
   announced on the next tank open via persisted seen-growth/seen-rank state.
5. **Community roster and behavior:** the roster is built from rank as fixed
   groups: rank 2 Guppy, 3 Molly, 4 Pufferfish, 5 Catfish, 6 **Neon Tetra ×3**,
   7 **Corydoras ×2**, 8 **Betta**. The rank-8 Betta is skipped when the main
   fish is already a Betta, enforcing one Betta per tank; roster sync also
   repairs any duplicate. Schools share a leader/formation so all members move
   together. Neon Tetras prefer mid-water and dart as a tight three-fish school.
   Corydoras crawl along the sand as a pair and, once per minute counted from
   group birth, all rise for a 4-second ascent, hold at the surface for 6
   seconds, and descend for 4 seconds before returning to the sand. Bettas are
   solitary patrol fish with an enlarged flare frame. Every species has its own
   depth band and speed profile (`FishPetCommunity`).
6. **Scenery:** Filter no longer cycles decor. Castle is visible at rank 2,
   Chest from rank 3, both from rank 4; the old rank-5 extra plant block is
   replaced by the new plant progression. New plants unlock as Anubias Nana
   (rank 2), Amazon Sword (3), Java Fern (4), Dwarf Hairgrass (5), Hornwort (6),
   Cryptocoryne (7). New hardscape is a driftwood arch (4), dragon stone (7),
   and a slate cave (8). The interactive tank and sleep screen share all of
   this through `FishPetScene`. The current art is redrawn from source sheets
   (see item 8), with two-frame plant sway and animated chest bubbles.
7. **Sleep intervals:** live sleep choices are 30 min and 1 h; 15 minutes is
   retired. New tanks default Sleep Screen OFF, with Static as the first enabled
   mode (OFF→Static→30m→1h). Timer wakes never write state. Live sleep wakes
   render the same community roster; Corydoras surface phase is deterministic
   from wake time.
8. **Stage art / scenery scope:** eight species (four starters plus
   Pufferfish, Catfish, Neon Tetra, Corydoras) × five growth stages × two
   frames, plus dedicated bloated Pufferfish frames, converted from seven
   source sheets in `assets/fishpet/` by `scripts/gen_fish_sprites.py` into
   byte-packed 1-bit outline/fill masks at native 1× display size. Fish are
   12–66 px wide across stages (Neon Tetra/Corydoras smaller); scenery
   includes nine drawn plant species (two-frame sway), driftwood arch, dragon
   stone, slate cave, castle/chest, shrimp/snail crew, 28×28 toolbar icons,
   and a floating heart. The generator uses Pillow, NumPy, and SciPy (added to
   `scripts/requirements.txt`); regenerated headers must be clang-format
   cleaned. Preview sheets are `docs/screenshots/fishpet_growth_stages.png`,
   `fishpet_decor_icons.png`, and `fishpet_scenery_puffer.png`. High-resolution
   source sheets are never embedded in firmware.
9. **Verification:** host tests cover the model, roster progression, Betta
   invariant, formations, and Corydoras cycle (`test/fishpet/`). The simulator
   regression renders ranks 1–8, rank-unlock announcements, the high-rank sleep
   screen, and legacy migration (`scripts/test_fishpet.py`); the generator
   reproduces its headers deterministically before the formatting pass. Flash
   remains well inside the C3 budget (release image 6,026,096 bytes, 527,504
   bytes free in OTA; RAM 75,532 / 327,680); no full-screen buffer, PSRAM, or
   heap sprite allocation was added.
10. **Scope:** responsive shared layout for X3 and X4; the interactive and sleep
    screens use the same environment renderer, stage sprites, and community
    roster.
11. **Tank polish / effects:** four-phase water shimmer, staggered two-frame
    plant sway, chest bubbles, pufferfish bloat with dedicated bloated frames
    (periodic, proximity-startled, or after Clean/Filter/Play), Clean sparkle
    pass, six-bubble Filter sweep, and a floating Play heart. The Sleep tool
    clears transient effect frames (`cleanFrames_`, `pufferPuffFrames_`, and
    puffer cooldown). Active animation cadence remains the designed **900 ms**;
    all transient effects remain outside the save format.
12. **Partial-only flicker policy:** the interactive tank uses
    `FAST_REFRESH` for every update; HALF/FULL cleanup has been removed from
    entry, Clean, the 20-second auto-pause transition, the old periodic
    every-20-fast-update pass, and celebration end. The fish sleep screen on
    manual entry and 30m/1h live timer wakes also uses `FAST_REFRESH` only.
    Gradual e-ink ghosting is accepted deliberately to keep the tank free of
    full black flashes. The battery-saving 20 s auto-pause still stops drawing
    after no input and any button resumes it, but no longer triggers a
    full-refresh cleanup. Timer wakes continue to write no save state.
13. **Start Fresh option:** the toolbar has a **Fresh** slot (egg-plus glyph)
    after Sleep. Pressing Confirm while Fresh is selected opens the
    shared `ConfirmationActivity` prompt with Cancel as the default selection
    (Down then Confirm chooses Start Fresh). Confirming deletes
    `/.crosspoint/fishpet.dat` through `FishPetReward`, clears growth, care,
    rank, tool XP, age, sleep mode and transient effects, and returns to the
    starter-species chooser for a new fixed-species fish. Cancelling, or a
    save-delete failure, leaves the current tank untouched and reports status.
    A short input guard after the dialog closes prevents its closing Confirm
    release from reopening the prompt or selecting a species. Exiting the fresh
    chooser without picking a species leaves no save. Simulator regressions
    cover cancel, erase-and-exit, and erase-and-reselect; the dialog screenshot
    is `docs/screenshots/fishpet_start_fresh.png`.
14. **Reading Mystery Eggs:** every 3 finished books from the aggregated reading
    stats adds one Mystery Egg; first activation backfills up to 3 eggs for
    books finished before the feature existed, and pending eggs are capped at
    9. The Eggs toolbar slot opens one egg manually, shows a reveal overlay,
    and hatches one bonus individual of an unlocked non-Betta tankmate species
    (one bonus per species). Eggs wait when no tankmate is unlocked yet; after
    all six eligible species have their bonus, an egg becomes a +5 Care treat.
    Start Fresh clears pending eggs and bonus tankmates and establishes a new
    reading baseline. Egg state lives in the former trailing padding of the
    64-byte `FSH3` record (last-books count, egg count, bonus mask, flags);
    older saves read as zero and receive the capped first-run backfill. Host
    tests cover award/cap/serialization/roster/formation logic; simulator tests
    cover reading backfill, a random hatch, and waiting at rank 1. The hatch
    screenshot is `docs/screenshots/fishpet_mystery_egg.png`. Configurable
    cadence/progress (Phase 1A) is implemented in item 15; optional multiple
    bonuses per species (Phase 1B) remain planned in
    [fishpet-mystery-eggs-plan.md](fishpet-mystery-eggs-plan.md).

15. **Configurable egg cadence and progress:** `eggFlags` bits 1–2 select
    3 / 5 / 10 finished books per egg (default 3), stored in the existing
    `FSH3` record with no size or magic change. Holding Confirm opens the Tank
    Menu (a `OptionPopup` list with the three cadence choices); selecting a row
    saves immediately and re-runs the reading check under the new cadence. The
    info row shows `Next egg x/y` or `Eggs full` plus the `Hold Confirm: Menu`
    hint. Start Fresh preserves the chosen cadence. Host tests cover cadence
    helpers, serialization, and 5/10-book awards; simulator tests cover the
    long-press menu, a 5-book selection, and 5-book reading backfill. The menu
    screenshot is `docs/screenshots/fishpet_egg_cadence.png`. The same Tank
    Menu also offers manual de-ghost refresh and Tank info (item 16).

16. **Tank Menu extras and ambient life:** the Tank Menu also offers
    **Refresh screen (de-ghost)** and **Tank info**. The refresh is a
    user-selected HALF refresh only; automatic tank/sleep updates remain
    FAST-only. Tank info overlays fish/stage, rank, care XP, roster/bonus
    counts, egg progress, age and sleep mode. Ambient additions include
    community fish darting toward feeding flakes, Corydoras/Catfish foraging
    toward waste, and pearling bubbles on healthy lit plants. Header, chooser
    and info spacing were tightened to fit the extra progress line. The Tank
    Info screenshot is `docs/screenshots/fishpet_tank_info.png`.
