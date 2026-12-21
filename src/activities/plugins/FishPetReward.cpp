#include "FishPetReward.h"

#include <GfxRenderer.h>
#include <HalStorage.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "FishPetCommunity.h"
#include "FishPetLayout.h"
#include "FishPetRareSprites.h"
#include "FishPetScene.h"
#include "FishPetStageSprites.h"
#include "activities/reader/GlobalReadingStats.h"
#include "fontIds.h"

namespace fishpet {

namespace {
uint64_t currentEpoch() {
  const time_t now = std::time(nullptr);
  return (now > 1700000000) ? static_cast<uint64_t>(now) : 0;
}

int clampRange(int value, int lo, int hi) { return (hi < lo) ? lo : std::max(lo, std::min(hi, value)); }
}  // namespace

bool loadPetStateFromFile(PetState& state, bool* migrated) {
  if (migrated) *migrated = false;
  HalFile file;
  if (!Storage.openFileForRead("FISH", kSavePath, file)) return false;
  uint8_t buf[kPersistedStateSize];
  std::memset(buf, 0, sizeof(buf));
  const int n = file.read(buf, sizeof(buf));
  file.close();
  if (n <= 0) return false;
  return deserializePetState(buf, static_cast<size_t>(n), state, migrated);
}

bool savePetStateToFile(const PetState& state) {
  uint8_t buf[kPersistedStateSize];
  const size_t n = serializePetState(state, buf, sizeof(buf));
  if (n == 0) return false;
  HalFile file;
  if (!Storage.openFileForWrite("FISH", kSavePath, file)) return false;
  file.write(buf, n);
  file.close();
  return true;
}

bool deletePetStateFile() {
  if (!Storage.exists(kSavePath)) return true;
  return Storage.remove(kSavePath);
}

uint8_t collectReadingEggs(PetState& state, uint32_t* completedBooks) {
  const GlobalReadingStats stats = GlobalReadingStats::loadAggregated();
  if (completedBooks) *completedBooks = stats.completedBooks;
  return awardReadingEggs(state, stats.completedBooks);
}

ReadingStatsSnapshot loadReadingStatsSnapshot() {
  const GlobalReadingStats stats = GlobalReadingStats::loadAggregated();
  ReadingStatsSnapshot snap;
  snap.completedBooks = stats.completedBooks;
  snap.totalReadingSeconds = stats.totalReadingSeconds;
  snap.totalPagesTurned = stats.totalPagesTurned;
  snap.longestReadingStreak = stats.longestReadingStreak;
  return snap;
}

uint8_t collectReadingBadges(PetState& state, uint16_t* outNewMask, ReadingStatsSnapshot* outStats) {
  const ReadingStatsSnapshot snap = loadReadingStatsSnapshot();
  if (outStats) *outStats = snap;
  return awardReadingBadges(state, snap, outNewMask);
}

void resetReadingEggs(PetState& state) {
  const uint8_t cadenceBits = state.eggFlags & kEggCadenceMask;
  state.eggCount = 0;
  state.bonusTankmates = 0;
  state.eggFlags = static_cast<uint8_t>(kEggFlagInitialized | cadenceBits);
  state.lastBooksCount = GlobalReadingStats::loadAggregated().completedBooks;
  state.unlockedBadgesMask = 0;
  state.rareUnlocksMask = 0;
  state.rareHiddenMask = 0;
  state.specialEggCount = 0;
  state.tankStyleBits = 0;
}

void awardCare(uint32_t points) {
  if (points == 0) return;
  PetState state;
  if (!loadPetStateFromFile(state)) state = PetState{};
  const uint64_t now = currentEpoch();
  if (now != 0) applyElapsed(state, now);
  addCare(state, points);
  state.happy = static_cast<uint8_t>(std::min(100, static_cast<int>(state.happy) + 2));
  savePetStateToFile(state);
}

uint32_t sleepRefreshMinutes() {
  PetState state;
  if (!loadPetStateFromFile(state) || !hasSpecies(state)) return 0;
  return sleepRefreshMinutes(state.sleepMode);
}

bool isSleepScreenEnabled() {
  PetState state;
  if (!loadPetStateFromFile(state)) return false;
  return state.sleepMode != SleepOff && hasSpecies(state);
}

uint8_t renderSleepScreen(GfxRenderer& renderer) {
  PetState state;
  if (!loadPetStateFromFile(state)) state = PetState{};
  const uint64_t now = currentEpoch();
  if (now != 0) applyElapsed(state, now);

  const bool live = state.sleepMode == Sleep30m || state.sleepMode == Sleep60m;
  const uint32_t refreshMin = sleepRefreshMinutes(state.sleepMode);
  uint8_t frame = 0;
  if (live && now != 0 && refreshMin > 0) {
    // One deterministic frame per timer wake (0..5). No state write is made.
    frame = static_cast<uint8_t>((now / (static_cast<uint64_t>(refreshMin) * 60ULL)) % 6ULL);
  }

  if (!hasSpecies(state)) {
    // Defensive fallback; normally the sleep screen is only enabled after a
    // species has been chosen.
    state.species = Goldfish;
  }
  const uint8_t rank = rankForCare(state.carePoints);
  const uint8_t growth = (state.growth < GrowthCount) ? state.growth : Egg;
  const int displayW = fishart::stageDisplayWidth(state.species, growth);
  const int displayH = fishart::stageDisplayHeight(state.species, growth);

  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const AquariumLayout layout = computeAquariumLayout(W, H, true);

  renderer.clearScreen(0xFF);
  renderer.drawText(UI_12_FONT_ID, 20, 32, "Virtual Aquarium", true, EpdFontFamily::BOLD);
  char header[48];
  std::snprintf(header, sizeof(header), "%s | %s", speciesName(state.species), growthName(growth));
  const int headerW = renderer.getTextWidth(UI_10_FONT_ID, header, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, std::max(20, W - 20 - headerW), 38, header, true, EpdFontFamily::BOLD);
  drawGrowthPips(renderer, 20, 56, growth);

  const int tx = layout.tankX;
  const int tw = layout.tankW;
  const int sandTop = layout.sandTop;
  const int waterTop = layout.waterTop;

  // Deterministic crew positions from the wake frame.
  AquariumCrew crew;
  crew.shrimpX =
      tx + 80 + static_cast<int>((static_cast<unsigned>(frame) * 29U) % static_cast<unsigned>(std::max(80, tw - 220)));
  crew.snailX =
      tx + 120 +
      static_cast<int>((static_cast<unsigned>(frame) * 17U + 70U) % static_cast<unsigned>(std::max(80, tw - 220)));
  crew.shrimpVx = (frame & 1) ? -5 : 5;
  crew.snailVx = (frame & 2) ? -2 : 2;

  // Main fish position: swims on live wakes, rests near the sand in static mode.
  int fx;
  int fy;
  if (live) {
    const int rangeX = std::max(80, tw - 160);
    const int rangeY = std::max(80, sandTop - waterTop - displayH - 24);
    fx = tx + 40 + static_cast<int>((static_cast<unsigned>(frame) * 53U) % static_cast<unsigned>(rangeX));
    fy = waterTop + 28 + static_cast<int>((static_cast<unsigned>(frame) * 41U) % static_cast<unsigned>(rangeY));
  } else {
    fx = tx + tw / 2 - displayW / 2;
    fy = sandTop - displayH - 4;
  }
  fy = clampRange(fy, waterTop + 8, std::max(waterTop + 8, sandTop - displayH - 2));

  drawAquariumEnvironment(renderer, layout, state, rank, static_cast<int>(frame), false, crew, fx, fy);

  const bool flip = live && ((frame & 1) != 0);
  if (growth == Egg) {
    // Eggs rest on the sand at the centre.
    const int ex = tx + tw / 2 - displayW / 2;
    const int ey = sandTop - displayH + 4;
    drawTankFish(renderer, state, state.species, ex, ey, 1, frame);
  } else {
    drawTankFish(renderer, state, state.species, fx, fy, flip ? -1 : 1, frame);
  }

  if (!live) {
    renderer.drawText(UI_12_FONT_ID, fx + displayW + 4, fy - 24, "Zzz", true, EpdFontFamily::BOLD);
  } else {
    // Rising bubbles above the main fish.
    const int bx = fx + (flip ? 6 : displayW - 12);
    const int frameI = static_cast<int>(frame);
    renderer.drawRect(bx, fy - 14 - ((frameI * 11) % 24), 7, 7, 1, true);
    renderer.drawRect(bx + 8, fy - 30 - ((frameI * 17) % 24), 5, 5, 1, true);
  }

  // Fixed-species community groups at the shared growth tier. The Betta
  // group is absent from the roster when the main fish is a Betta.
  const Roster roster = buildRoster(state);
  for (uint8_t gi = 0; gi < roster.count; ++gi) {
    const RosterGroup& group = roster.groups[gi];
    const SpeciesProfile& profile = speciesProfile(group.species);
    const int gw = fishart::stageDisplayWidth(group.species, growth);
    const int gh = fishart::stageDisplayHeight(group.species, growth);
    const int padX = groupHorizontalPadding(group.kind);
    const int fullMinY = waterTop + 8;
    const int fullMaxY = std::max(fullMinY, sandTop - gh - 4);
    const int rangeX = std::max(1, tw - 124 - gw - 2 * padX);
    const int gx = tx + 60 + padX +
                   static_cast<int>((static_cast<unsigned>(frame) * 37U + static_cast<unsigned>(gi) * 53U +
                                     static_cast<unsigned>(group.species) * 17U) %
                                    static_cast<unsigned>(rangeX));
    int gy = fullMaxY;
    if (group.kind == GroupKind::BottomGrazer) {
      if (live) {
        const uint32_t cycleElapsed =
            static_cast<uint32_t>((now * 1000ULL + static_cast<uint64_t>(gi) * 13000ULL) % kCoryCycleMs);
        const uint8_t depth = coryDepthPercent(cycleElapsed);
        gy = fullMinY + ((fullMaxY - fullMinY) * static_cast<int>(depth) + 50) / 100;
      }
    } else {
      const int bandMinY = fullMinY + ((fullMaxY - fullMinY) * profile.minDepthPct + 50) / 100;
      const int bandMaxY = fullMinY + ((fullMaxY - fullMinY) * profile.maxDepthPct + 50) / 100;
      const int spanY = std::max(1, bandMaxY - bandMinY + 1);
      gy = bandMinY + static_cast<int>((static_cast<unsigned>(frame) * 13U + static_cast<unsigned>(gi) * 29U +
                                        static_cast<unsigned>(group.species) * 11U) %
                                       static_cast<unsigned>(spanY));
    }
    gy = clampRange(gy, fullMinY, fullMaxY);
    const bool gflip = ((frame + gi * 3U + group.species) & 1U) != 0;
    const bool pufferPuffed = live && ((frame % 3U) == 2U);
    drawTankFishGroup(renderer, state, group.species, group.count, group.kind, gx, gy, gflip ? -1 : 1,
                      static_cast<uint8_t>(frame + gi), layout, pufferPuffed);
  }

  // Unlocked and visible rare badge pets also appear calmly on the sleep screen.
  for (uint8_t r = 0; r < kRareFishCount; ++r) {
    if (!isRareVisible(state, r)) continue;
    const auto& sp = fishart::rareSprite(r);
    const int rxRange = std::max(1, tw - 48 - sp.width);
    const int rx = tx + 24 + static_cast<int>((static_cast<unsigned>(frame) * 43U + r * 71U) % static_cast<unsigned>(rxRange));
    int ry = sandTop - sp.height - 2;
    if (r == RareAngelfish || r == RareGlassCatfish || r == RareTurtle) {
      const int ryRange = std::max(1, sandTop - waterTop - sp.height - 40);
      ry = waterTop + 16 + static_cast<int>((static_cast<unsigned>(frame) * 19U + r * 37U) % static_cast<unsigned>(ryRange));
    }
    fishart::drawOutlinedPackedSprite(renderer, sp, rx, ry, 1, ((frame + r) & 1U) != 0);
  }

  char footer[64];
  if (live) {
    std::snprintf(footer, sizeof(footer), "[ LIVE %s ]  [ ALGAE: %u%% ]  [ RANK %u ]", sleepModeLabel(state.sleepMode),
                  unsigned(state.algae), unsigned(rank));
  } else {
    std::snprintf(footer, sizeof(footer), "[ SLEEPING ]  [ ALGAE: %u%% ]  [ RANK %u ]", unsigned(state.algae),
                  unsigned(rank));
  }
  drawTankFooter(renderer, layout, footer);
  renderer.drawCenteredText(UI_10_FONT_ID, layout.sleepWakeY, "Press Power to wake", true);
  return frame;
}

}  // namespace fishpet
