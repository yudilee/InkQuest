# Fish Tank / Virtual Aquarium — Gameplay & Device-Profile Plan

**Status:** proposal only — no gameplay or firmware behavior changed yet.

**Scope:** `FishPetActivity`, `FishPetReward.h`, `FishPetSprites.h`, the sleep-screen
integration in `main.cpp` / `SleepActivity`, and save compatibility for
`/.crosspoint/fishpet.dat`.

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
  loop and the offline calculation. There is no visible next-evolution goal.
- **The sleep screen shows stale state.** `renderSleepScreen()` reads the saved
  file directly and does not apply elapsed decay/evolution for display; the live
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
   rewards reading, with seven tools, community fish, decor, and an optional
   sleep-screen aquarium.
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

---

## 3. Proposed gameplay model

### 3.1 Unified progression (recommended)

Replace the separate stage/level thresholds with a single care-XP tier table.
Proposed thresholds:

| Care XP | Main form | Care level | Companion unlocked |
|---:|---|---:|---|
| 0–4 | Egg | 1 | — |
| 5–24 | Baby Fry | 1 | — |
| 25–64 | Goldfish | 2 | Guppy |
| 65–119 | Guppy **or** Betta | 3 | Molly |
| 120–199 | Molly | 4 | Pufferfish |
| 200+ | Molly (max) | 5 | Catfish |

- At the 65-XP boundary, choose **Betta** if the tank is healthy at that moment
  (`algae <= 20`, `sick == 0`, `happy >= 60`); otherwise choose **Guppy**.
  Both branches continue to Molly at 120 XP.
- Age remains a safety net for the first two stages (hatch at ~5 min, Goldfish
  by ~2 h) so an untouched tank does not stay an egg forever. Adult stages
  require care XP, preserving the Read-to-Earn incentive.
- Existing saves should be caught up to the highest tier they qualify for on
  load; no reset.
- Remove the duplicated `levelForCare()` threshold definitions and derive
  companions from the same tier function.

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
- Show a compact XP/next-form indicator in the footer (e.g.
  `LVL 3 · 42/65 XP` or `Next: Molly at 120 XP`) so the player can see progress.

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
- Apply elapsed decay/evolution **for display only** while rendering the sleep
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
- Store new fields needed by the model: per-tool last-award timestamps, daily
  tool-XP count/date, and any version/metadata needed for deterministic offline
  decay.
- Centralize the format in one shared aquarium state module used by:
  `FishPetActivity`, `fishpet::awardCare()`, and `fishpet::renderSleepScreen()`.
- Add a dirty flag plus debounced save:
  - schedule a save ~30–60 s after state changes;
  - force save on Back/exit, sleep/power transition, and important milestones
    (evolution, reading session award);
  - never write on paused idle frames or sleep-screen timer animation.
- Keep the award path safe if state is read between activities; `awardCare`
  still performs a read-modify-write but at most once per reading session.

---

## 5. Verification plan

### Unit/host tests (new)

Create a host-testable aquarium model (no renderer dependency) and test:

- evolution boundaries: 0/4/5/24/25/64/65/119/120/199/200 XP;
- guppy/betta branch conditions and both branches reaching Molly;
- offline decay over 1 h, 1 day, 7 days, clock rollback/invalid clock;
- tool XP cooldowns, daily cap, no award when action is a no-op;
- sickness thresholds and medical cure;
- FSH2 → FSH3 migration, corrupted magic/short file/version fallback;
- sleep-screen state derivation without file writes.

### Simulator tests

- **Layout:** assert the computed tank/toolbar/stats/hints rectangles fit inside
  both 480×800 and 528×792 with no overlap or off-screen coordinates.
- **Input:** scripted tool sequence verifies effects, cooldowns, XP cap,
  evolution status, and persistence after exit/re-entry.
- **Profile cadence:** with a fake clock, verify no redraw requests during
  paused state, correct active/idle/pause transitions, and correct
  HALF/FAST update schedule.
- **Sleep:** verify static and live sleep render paths use the shared layout;
  verify a simulated timer wake does not write the save file when only the
  animation frame changed.
- **Visual:** render both screen profiles and inspect output (and/or image
  snapshots in CI) for clipped decor, fish bounds, and bottom-row overlap.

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
| 1 | State/model extraction, save migration FSH2→FSH3, unified evolution/XP table, X3/X4 layout | Molly reachable; correct X3 geometry; model tests |
| 2 | Tool cooldowns/XP cap, health rules, decor milestones, XP/next-form UI, age formatting | Farm-resistant, understandable gameplay |
| 3 | Adaptive cadence/poll/pause, debounced saves, sleep-screen no-write animation and shared renderer | Battery/SD/e-ink profile improvements |
| 4 | Bitwise sprite blitter, ghosting counter, optional static-layer cache; optional window-update spike | Lower CPU/draw calls; controlled ghosting |
| 5 | Full simulator/device verification, docs/changelog update | Release-ready behavior and evidence |

Most of the benefit comes from phases 0–3; phase 4 is performance hardening
after measurement. No new full-screen RAM buffer or new font assets should be
introduced.

---

## 7. Decisions to confirm before implementation

1. **Progression table:** accept the 5/25/65/120/200 XP tiers and
   Guppy/Betta → Molly path?
2. **Tool XP:** accept per-tool 30-minute cooldowns plus a daily 8-XP tool cap,
   or remove tool XP entirely so only reading evolves the fish?
3. **Decor:** make decor a level milestone (recommended) or add a dedicated
   decorate action?
4. **Sleep intervals:** keep 15 min as legacy or restrict live sleep to 30 min
   / 1 h with Static as the default?
5. **Scope:** X3 + X4 only, or must this remain layout-safe for every runtime
   display profile?

Once those are settled, phase 0 should be implemented first so the performance
changes are driven by measurements rather than guesses.
