#include "FishPetReward.h"

#include <GfxRenderer.h>
#include <HalStorage.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "FishPetLayout.h"
#include "FishPetScene.h"
#include "FishPetStageSprites.h"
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
  const int displayW = fishart::stageDisplayWidth(growth);
  const int displayH = fishart::stageDisplayHeight(growth);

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
    const int ex = tx + tw / 2 - fishart::stageDisplayWidth(growth) / 2;
    const int ey = sandTop - displayH + 4;
    drawTankFish(renderer, state, state.species, ex, ey, 1, frame);
  } else {
    drawTankFish(renderer, state, state.species, fx, fy, flip ? -1 : 1, frame);
  }

  if (!live) {
    renderer.drawText(UI_12_FONT_ID, fx + fishart::stageDisplayWidth(growth) + 4, fy - 24, "Zzz", true,
                      EpdFontFamily::BOLD);
  } else {
    // Rising bubbles above the main fish.
    const int bx = fx + (flip ? 6 : fishart::stageDisplayWidth(growth) - 12);
    const int frameI = static_cast<int>(frame);
    renderer.drawRect(bx, fy - 14 - ((frameI * 11) % 24), 7, 7, 1, true);
    renderer.drawRect(bx + 8, fy - 30 - ((frameI * 17) % 24), 5, 5, 1, true);
  }

  // Fixed-species tankmates at the same growth tier.
  const int rangeStepX = std::max(80, tw - 190);
  const int minY = waterTop + 18;
  const int maxY = std::max(minY, sandTop - displayH - 12);
  auto drawMate = [&](uint8_t species, int seed, int ySeed) {
    // All tankmates keep the same species forever; only the shared tank
    // growth stage changes their size.
    const int mx =
        tx + 60 + static_cast<int>((static_cast<unsigned>(frame) * 37U + seed) % static_cast<unsigned>(rangeStepX));
    const int span = std::max(1, maxY - minY);
    const int my = minY + static_cast<int>((static_cast<unsigned>(frame) * 13U + ySeed) % static_cast<unsigned>(span));
    const bool mflip = ((frame + (seed / 17)) & 1) != 0;
    drawTankFish(renderer, state, species, mx, clampRange(my, minY, maxY), mflip ? -1 : 1, frame);
  };
  if (rank >= 2) drawMate(Guppy, 90, 0);
  if (rank >= 3) drawMate(Molly, 40, 20);
  if (rank >= 4) drawMate(Pufferfish, 120, 50);
  if (rank >= 5) {
    // Catfish stays close to the sand.
    const int cx =
        tx + 70 +
        static_cast<int>((static_cast<unsigned>(frame) * 31U + 150U) % static_cast<unsigned>(std::max(80, tw - 180)));
    drawTankFish(renderer, state, Catfish, cx, std::max(waterTop + 8, sandTop - displayH - 2), (frame & 1) ? -1 : 1,
                 frame);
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
