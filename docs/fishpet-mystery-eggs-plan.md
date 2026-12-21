# Fish Tank — Reading Mystery Eggs: Implementation Plan

**Status:** Phase 0 is implemented and released (`crossink` commit `9cfd3c11`, release commit
`9a3dbc8`). Phase 1A (configurable cadence, Tank Menu, and next-egg progress) is implemented in
the current working tree. This document records the shipped baseline and plans the next iteration.

**Roadmap context**

This sits in the broader aquarium backlog:

- **Done:** Reading Mystery Eggs (Phase 0), including reading backfill, hatch reveal, bonus
  tankmates, and Start Fresh reset.
- **Done:** configurable cadence, Tank Menu, and next-egg progress (Phase 1A).
- **Later / optional:** multiple bonuses per species (Phase 1B), species body language, care and
  cooldown cues, a tank menu for auto-pause/light/refresh, an animated species chooser,
  milestone postcards/archive, localization, and atomic saves.

**Product constraints**

- The main fish keeps its species for life; an egg only adds a bonus tankmate.
- One Betta per tank is absolute, so Betta is never an egg outcome.
- Tankmate outcomes must be unlocked by the current tank rank.
- The 64-byte `FSH3` save must remain readable; any layout change needs an explicit migration.
- Target hardware remains the ESP32-C3 X3/X4: no PSRAM, 1-bit display, partial-only tank refresh.
- Eggs are opened manually; eggs and bonus tankmates are cleared by Start Fresh.

---

## Phase 0 — shipped baseline

### Requirements

1. Award a Mystery Egg for every 3 completed books in the aggregated reading stats.
2. Backfill up to 3 eggs on first activation for books finished before the feature existed.
3. Allow up to 9 unopened eggs.
4. Open an egg manually from the tank toolbar and show a hatch reveal.
5. Hatch one bonus individual of an already-unlocked non-Betta tankmate species.
6. Allow at most one bonus individual per species; exclude Betta.
7. Wait if no tankmate is unlocked; once all eligible species have a bonus, turn an egg into a
   `+5 Care` treat.
8. Preserve the save format and clear egg state on Start Fresh.

### Data and persistence

The trailing bytes of the existing 64-byte `FSH3` record carry egg state:

| Offset | Field | Purpose |
| --- | --- | --- |
| 56–59 | `lastBooksCount` (u32) | Reading high-water mark used to award milestones |
| 60 | `eggCount` | Pending eggs, capped at 9 |
| 61 | `bonusTankmates` | One bit per eligible species with an egg bonus |
| 62 | `eggFlags` | Bit 0 = reading baseline initialized |
| 63 | spare | Currently unused; available if more setting bits are needed |

Older saves read these bytes as zero, so the first reading check performs the capped backfill.
`awardReadingEggs()` keeps the high-water mark at the last awarded multiple so milestones are not
lost when the pending cap is hit; opening an egg allows the next tank visit to award the remainder.
`resetReadingEggs()` clears eggs/bonuses and moves the baseline to the current book count.

### Flow

- Tank entry (`FishPetActivity::onEnter`) collects reading eggs and shows `Mystery Egg earned!` if
  any were added.
- The toolbar has a ninth slot, **Eggs**, before **Fresh**, with a count badge.
- Confirming on Eggs picks a random eligible species from `buildRoster(pet)`, adds the bonus bit,
  updates the live community, and shows a five-frame reveal overlay.
- Bonus species add one individual to their existing roster group; extra formation offsets cover
  a second single fish, a fourth Neon Tetra, and a third Corydoras.
- Start Fresh resets pending eggs, bonuses, and the reading baseline.

### Verification

Host tests cover reading awards/caps, serialization, bonus selection, roster counts, Betta
exclusion, and extra formation offsets. The simulator suite covers reading backfill, a random
hatch, rank-1 waiting, Start Fresh reset, and the existing rank/sleep matrix.

---

## Phase 1 — implemented and planned follow-ups

The two follow-ups discussed after Phase 0 are **configurable cadence** and **multiple bonus
individuals per species**. Phase 1A is implemented; Phase 1B remains a separate decision.

### 1A. Configurable cadence and progress (implemented)

**Goal:** let the player choose 3, 5, or 10 completed books per egg and show progress toward the
next egg, without changing the save format.

**Storage:** `eggFlags` bits 1–2 hold cadence (`0 = 3`, `1 = 5`, `2 = 10`); offset 63 remains
spare. Old saves default to 3. The backfill cap and pending cap stay 3 and 9 respectively; changing
cadence does not reinterpret old high-water counts. Start Fresh preserves the chosen cadence.

**Logic:**

- Add a cadence accessor and validation in `FishPetState`.
- Make `awardReadingEggs()` use the selected cadence.
- Add a read-only progress helper that returns books toward the next egg, or `eggs full`.
- Keep the no-loss high-water behavior and the Start Fresh baseline reset.

**UI:**

- Holding Confirm opens a **Tank Menu** `OptionPopup` with `Egg cadence: every 3 / 5 / 10 books`.
- The info row shows `Next egg x/y` or `Eggs full`, plus `Hold Confirm: Menu`.
- The same Tank Menu also exposes manual de-ghost refresh and Tank Info; the
  refresh is explicit-only and automatic tank updates remain FAST-only.
- Keep the Eggs badge and hatch overlay unchanged.

**Implemented tasks:**

1. Model/serialization: cadence bits, defaulting, migration behavior.
2. Award/progress logic and host tests for 3/5/10, caps, stats drops, and backfill.
3. Tank Menu row and progress text.
4. Simulator test: long-press menu, 5-book selection, and 5-book milestone.
5. Docs/changelog/release metadata.

**Effort:** small; no save-format bump and no roster/formation changes.

### 1B. More than one bonus individual per species (later, if wanted)

**Goal:** allow a species to receive two or more bonus individuals, with an explicit cap.

**Why it is not in Phase 0:** one bit per species cannot count multiple bonuses, the current
tank can already reach 10 base fish, and extra members need new formation offsets and spacing.
The one-per-species cap keeps the tank readable and the format simple.

**Storage options:**

- Preferred: introduce `FSH4` with 2-bit per-species counts (six eligible species × 2 bits),
  reading and migrating the Phase 0 one-bit mask. Keep a version byte or new magic so an old
  build cannot misinterpret counts as a mask.
- Alternative: repack the trailing bytes with a layout marker. This avoids a magic bump but is
  harder to audit; only choose it if save compatibility requirements force it.

**Model and rendering:**

- Replace the bonus bit mask with per-species counts.
- `buildRoster()` adds the stored count to the base group count.
- `chooseEggTankmate()` respects the per-species cap and the total cap.
- Extend formation offsets for the new maximum counts (for example: 3 singles, 5 Neon Tetra,
  4 Corydoras), and review horizontal padding and tank density.
- Keep Betta excluded and keep the fallback care treat when the tank is full.

**UI and tests:**

- Hatch overlay can show `Guppy joined (1/2)`; repeated hatches keep the same reveal.
- Host tests for migration from the Phase 0 mask, per-species/total caps, roster counts, and
  formations; simulator tests for the hatch and full-tank fallback.

**Decisions required:** per-species cap, total bonus cap, and whether the extra fish are worth the
crowding and save migration. My recommendation is to keep one per species until these are decided.

### 1C. Optional later additions

- Weighted egg outcomes (tankmate / decor / treat) with a guaranteed result, if the tankmate pool
  is ever exhausted.
- A small notification when an egg is earned while reading outside the tank (the in-tank
  progress line is already part of Phase 1A).
- An archive/postcard of a tank before Start Fresh, if the player wants a record of retired fish.

---

## Implementation sequence

1. ~~Confirm Phase 1A scope: cadence values, Tank Menu gesture, and progress wording.~~ Done.
2. ~~Implement 1A with no save-format bump; run host and simulator tests.~~ Done.
3. Decide whether to pursue 1B. If yes, design the `FSH4` migration and formation/cap limits
   before writing code.
4. ~~Update README, changelog, plan, screenshots, firmware metadata, and release artifacts.~~
   Done for Phase 1A.
5. Keep automatic full refreshes out of the tank; any reveal remains a partial FAST update. The
   Tank Menu's manual de-ghost refresh is explicit-only.

## Recommendation

**1A** is implemented: the cadence is selectable in the Tank Menu, progress is visible in the
info row, and the save format is unchanged. Treat **1B** as a separate decision because it changes
persistence, tank density, and the fixed one-bonus-per-species design.
