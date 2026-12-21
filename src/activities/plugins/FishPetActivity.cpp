#include "FishPetActivity.h"

#include <HalDisplay.h>
#include <MappedInputManager.h>
#include <Memory.h>
#ifndef SIMULATOR
#include <esp_random.h>
#else
#include <random>
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "FishPetReward.h"
#include "FishPetScene.h"
#include "FishPetSprites.h"
#include "FishPetStageSprites.h"
#include "activities/util/ConfirmationActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {

constexpr unsigned long kPauseAfterMs = 20000UL;
constexpr unsigned long kActiveWindowMs = 8000UL;
constexpr unsigned long kActiveStepMs = 900UL;
constexpr unsigned long kIdleStepMs = 4000UL;
constexpr unsigned long kSleepStepMs = 10000UL;
constexpr unsigned long kSaveDebounceMs = 60000UL;
constexpr unsigned long kStatusMs = 2200UL;
constexpr unsigned long kMilestoneStatusMs = 3200UL;

const char* const kStarterDescriptions[fishpet::kStarterSpeciesCount] = {
    "Round body, big two-lobed fan tail",
    "Slim swimmer with a spotted fan tail",
    "Flowing halfmoon veil fins",
    "Plump body with bold vertical bars",
};

uint64_t currentEpoch() {
  const time_t now = std::time(nullptr);
  return (now >= static_cast<time_t>(fishpet::kValidEpochSec)) ? static_cast<uint64_t>(now) : 0;
}

uint32_t randomRoll() {
#ifndef SIMULATOR
  return esp_random();
#else
  static std::random_device random;
  return random();
#endif
}

int clampInt(int value, int lo, int hi) { return (hi < lo) ? lo : std::max(lo, std::min(hi, value)); }

void fitTextToBuffer(GfxRenderer& renderer, int fontId, const char* text, int maxW, EpdFontFamily::Style style,
                     char* out, size_t outCap) {
  if (!out || outCap == 0) return;
  if (!text) {
    out[0] = '\0';
    return;
  }
  if (renderer.getTextWidth(fontId, text, style) <= maxW) {
    std::snprintf(out, outCap, "%s", text);
    return;
  }
  const size_t length = std::strlen(text);
  char candidate[192] = "...";
  size_t keep = length;
  while (keep > 0) {
    --keep;
    std::snprintf(candidate, sizeof(candidate), "%.*s...", static_cast<int>(keep), text);
    if (renderer.getTextWidth(fontId, candidate, style) <= maxW) break;
  }
  std::snprintf(out, outCap, "%s", candidate);
}

void formatAge(uint32_t minutes, char* out, size_t cap) {
  if (minutes < 60) {
    std::snprintf(out, cap, "%lum", static_cast<unsigned long>(minutes));
  } else if (minutes < 24U * 60U) {
    if (minutes % 60 == 0) {
      std::snprintf(out, cap, "%luh", static_cast<unsigned long>(minutes / 60U));
    } else {
      std::snprintf(out, cap, "%luh%02lum", static_cast<unsigned long>(minutes / 60U),
                    static_cast<unsigned long>(minutes % 60U));
    }
  } else {
    std::snprintf(out, cap, "%lud %luh", static_cast<unsigned long>(minutes / (24U * 60U)),
                  static_cast<unsigned long>((minutes % (24U * 60U)) / 60U));
  }
}

}  // namespace

FishPetActivity::FishPetActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("FishPet", renderer, mappedInput) {}

void FishPetActivity::onEnter() {
  Activity::onEnter();
  prevOrientation_ = renderer.getOrientation();
  renderer.setOrientation(GfxRenderer::Portrait);

  choosingSpecies_ = false;
  speciesChoiceIdx_ = 0;
  loadedFromFile_ = false;
  dirty_ = false;
  milestoneSave_ = false;
  paused_ = false;
  ignoreInputUntil_ = 0;
  toolIdx_ = 0;
  lightOn_ = true;
  sleeping_ = false;
  animFrame_ = 0;
  foodX_ = foodY_ = toyX_ = toyY_ = -1;
  heartFrames_ = 0;
  celebrateFrames_ = 0;
  filterFrames_ = 0;
  cleanFrames_ = 0;
  pufferPuffFrames_ = 0;
  pufferCooldown_ = 0;
  hatchFrames_ = 0;
  hatchSpecies_ = fishpet::SpeciesUnset;
  statusMsg_.clear();
  statusUntil_ = 0;

  loadState();
  choosingSpecies_ = !fishpet::hasSpecies(pet_);
  if (choosingSpecies_) speciesChoiceIdx_ = 0;

  uint8_t newEggs = 0;
  if (!choosingSpecies_) {
    const uint8_t eggFlagsBefore = pet_.eggFlags;
    const uint32_t booksBefore = pet_.lastBooksCount;
    newEggs = fishpet::collectReadingEggs(pet_);
    if (newEggs > 0 || pet_.eggFlags != eggFlagsBefore || pet_.lastBooksCount != booksBefore) dirty_ = true;
  }

  const uint8_t beforeGrowth = pet_.growth;
  const uint8_t beforeRank = fishpet::rankForCare(pet_.carePoints);
  const unsigned long now = millis();
  lastStepAt_ = lastInputAt_ = lastSyncAt_ = lastSaveAt_ = now;
  syncElapsed(false);
  sleeping_ = (!choosingSpecies_ && pet_.sleepMode != fishpet::SleepOff);
  lightOn_ = !sleeping_;
  initActorsForLayout();
  if (!choosingSpecies_) {
    const uint8_t currentRank = fishpet::rankForCare(pet_.carePoints);
    const bool appeared = pet_.growth > beforeGrowth || currentRank > beforeRank;
    const bool unseen = pet_.growth > pet_.seenGrowth || currentRank > pet_.seenRank;
    if (appeared || unseen) {
      announceIfMilestone(std::min(beforeGrowth, pet_.seenGrowth), std::min(beforeRank, pet_.seenRank));
    }
  }
  if (newEggs > 0) {
    if (statusMsg_.empty()) {
      statusMsg_ = (newEggs == 1) ? "Mystery Egg earned!" : "Mystery Eggs earned!";
    } else {
      statusMsg_ += (newEggs == 1) ? " + Egg!" : " + Eggs!";
    }
    statusUntil_ = std::max(statusUntil_, millis() + kMilestoneStatusMs);
  }
  requestUpdate(true);
}

void FishPetActivity::onExit() {
  syncElapsed(false);
  saveStateNow();
  renderer.setOrientation(prevOrientation_);
  Activity::onExit();
}

void FishPetActivity::loadState() {
  pet_ = fishpet::PetState{};
  bool migrated = false;
  loadedFromFile_ = fishpet::loadPetStateFromFile(pet_, &migrated);
  if (!loadedFromFile_) pet_ = fishpet::PetState{};
  if (migrated) dirty_ = true;
}

void FishPetActivity::saveStateNow() {
  const bool shouldWrite = fishpet::hasSpecies(pet_) || loadedFromFile_ || pet_.carePoints > 0 || pet_.ageMinutes > 0 ||
                           pet_.toolXpToday > 0;
  bool ok = true;
  if (shouldWrite) ok = fishpet::savePetStateToFile(pet_);
  if (ok && fishpet::hasSpecies(pet_)) loadedFromFile_ = true;
  dirty_ = !ok;
  milestoneSave_ = false;
  lastSaveAt_ = millis();
}

bool FishPetActivity::syncElapsed(bool notify) {
  const uint64_t nowSec = currentEpoch();
  if (nowSec == 0) return false;
  const uint8_t beforeGrowth = pet_.growth;
  const uint8_t beforeRank = fishpet::rankForCare(pet_.carePoints);
  if (!fishpet::applyElapsed(pet_, nowSec)) return false;
  dirty_ = true;
  if (notify && fishpet::hasSpecies(pet_)) {
    if (pet_.growth > beforeGrowth || fishpet::rankForCare(pet_.carePoints) > beforeRank) {
      announceIfMilestone(beforeGrowth, beforeRank);
    }
  }
  return true;
}

bool FishPetActivity::announceIfMilestone(uint8_t beforeGrowth, uint8_t beforeRank) {
  const uint8_t newRank = fishpet::rankForCare(pet_.carePoints);
  const bool mainIsBetta = pet_.species == fishpet::Betta;
  if (pet_.growth > beforeGrowth) {
    std::string msg = "Grew into ";
    msg += fishpet::growthName(pet_.growth);
    msg += "!";
    if (newRank > beforeRank) {
      const char* unlock = fishpet::rankUnlockLabel(newRank, mainIsBetta);
      if (unlock && unlock[0]) {
        msg += " ";
        msg += unlock;
        msg += (newRank == 8 && mainIsBetta) ? " added!" : " joined!";
      }
    }
    statusMsg_ = msg;
  } else if (newRank > beforeRank) {
    const char* unlock = fishpet::rankUnlockLabel(newRank, mainIsBetta);
    if (unlock && unlock[0]) {
      statusMsg_ = "Rank ";
      statusMsg_ += static_cast<char>('0' + newRank);
      statusMsg_ += "! ";
      statusMsg_ += unlock;
      if (newRank == 8 && mainIsBetta) {
        statusMsg_ += " added!";
      } else if (newRank == 8) {
        statusMsg_ += " joined (only one)!";
      } else {
        statusMsg_ += " joined!";
      }
    } else {
      statusMsg_ = "Tank Rank up!";
    }
  } else {
    return false;
  }
  statusUntil_ = millis() + kMilestoneStatusMs;
  celebrateFrames_ = 4;
  milestoneSave_ = true;
  pet_.seenGrowth = pet_.growth;
  pet_.seenRank = newRank;
  syncCommunityToRoster();
  clampActorsToLayout();
  return true;
}

void FishPetActivity::selectSpecies(int idx) {
  if (idx < 0 || idx >= fishpet::kStarterSpeciesCount) return;
  syncElapsed(false);
  pet_.species = static_cast<uint8_t>(idx);
  fishpet::refreshGrowth(pet_);
  pet_.seenGrowth = pet_.growth;
  pet_.seenRank = fishpet::rankForCare(pet_.carePoints);
  choosingSpecies_ = false;
  dirty_ = true;
  sleeping_ = pet_.sleepMode != fishpet::SleepOff;
  lightOn_ = !sleeping_;
  foodX_ = foodY_ = toyX_ = toyY_ = -1;
  heartFrames_ = 0;
  filterFrames_ = 0;
  cleanFrames_ = 0;
  pufferPuffFrames_ = 0;
  pufferCooldown_ = 0;
  hatchFrames_ = 0;
  hatchSpecies_ = fishpet::SpeciesUnset;
  const uint8_t newEggs = fishpet::collectReadingEggs(pet_);
  initActorsForLayout();
  statusMsg_ = std::string(fishpet::speciesName(pet_.species)) + " is ready!";
  if (newEggs > 0) statusMsg_ += (newEggs == 1) ? " Mystery Egg!" : " Mystery Eggs!";
  statusUntil_ = millis() + kStatusMs;
  saveStateNow();
  requestUpdate(true);
}

void FishPetActivity::promptStartFresh() {
  auto confirm = makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, "Start Fresh?",
                                                         "Erase this fish and all tank progress.");
  if (!confirm) {
    statusMsg_ = "Could not open Start Fresh";
    statusUntil_ = millis() + kStatusMs;
    requestUpdate();
    return;
  }
  confirm->setOptionLabels("Cancel", "Start Fresh");
  startActivityForResult(std::move(confirm), [this](const ActivityResult& result) {
    const unsigned long now = millis();
    lastStepAt_ = lastInputAt_ = lastSyncAt_ = now;
    paused_ = false;
    // The confirmation activity's closing Confirm release can still be seen by
    // this parent loop; ignore input briefly so it cannot re-open the dialog or
    // auto-pick a species in the fresh chooser.
    ignoreInputUntil_ = now + 600UL;
    if (result.isCancelled) {
      statusMsg_ = "Start fresh cancelled";
      statusUntil_ = now + kStatusMs;
      return;
    }
    if (!fishpet::deletePetStateFile()) {
      statusMsg_ = "Could not erase tank save";
      statusUntil_ = now + kStatusMs;
      return;
    }
    resetTankToFresh();
  });
}

void FishPetActivity::resetTankToFresh() {
  pet_ = fishpet::PetState{};
  choosingSpecies_ = true;
  speciesChoiceIdx_ = 0;
  loadedFromFile_ = false;
  dirty_ = false;
  milestoneSave_ = false;
  paused_ = false;
  lightOn_ = true;
  sleeping_ = false;
  toolIdx_ = 0;
  animFrame_ = 0;
  foodX_ = foodY_ = toyX_ = toyY_ = -1;
  heartFrames_ = 0;
  celebrateFrames_ = 0;
  filterFrames_ = 0;
  cleanFrames_ = 0;
  pufferPuffFrames_ = 0;
  pufferCooldown_ = 0;
  hatchFrames_ = 0;
  hatchSpecies_ = fishpet::SpeciesUnset;
  fishpet::resetReadingEggs(pet_);
  statusMsg_.clear();
  statusUntil_ = 0;
  const unsigned long now = millis();
  lastStepAt_ = lastInputAt_ = lastSyncAt_ = lastSaveAt_ = now;
  groupCount_ = 0;
}

void FishPetActivity::hatchEgg() {
  if (pet_.eggCount == 0) {
    char msg[64];
    std::snprintf(msg, sizeof(msg), "No eggs yet - finish %u books", unsigned(fishpet::kBooksPerMysteryEgg));
    statusMsg_ = msg;
    statusUntil_ = millis() + kStatusMs;
    requestUpdate();
    return;
  }
  const uint8_t rank = fishpet::rankForCare(pet_.carePoints);
  const uint8_t species = fishpet::chooseEggTankmate(pet_, randomRoll());
  if (species == fishpet::SpeciesUnset) {
    if (rank < fishpet::kMaxTankRank) {
      statusMsg_ = "Egg waits for the next tankmate unlock";
      statusUntil_ = millis() + kStatusMs;
      requestUpdate();
      return;
    }
    // Every eligible tankmate already has its egg bonus; the egg becomes a
    // small care treat instead of being stuck forever.
    --pet_.eggCount;
    fishpet::addCare(pet_, fishpet::kMysteryEggTreatCare);
    pet_.happy = static_cast<uint8_t>(std::min<int>(100, static_cast<int>(pet_.happy) + 5));
    celebrateFrames_ = 4;
    statusMsg_ = "All tankmates collected! Egg +5 Care";
    statusUntil_ = millis() + kMilestoneStatusMs;
    dirty_ = true;
    saveStateNow();
    requestUpdate();
    return;
  }
  pet_.bonusTankmates |= static_cast<uint8_t>(1u << species);
  --pet_.eggCount;
  hatchSpecies_ = species;
  hatchFrames_ = 5;
  statusMsg_.clear();
  statusUntil_ = 0;
  syncCommunityToRoster();
  dirty_ = true;
  saveStateNow();
  requestUpdate();
}

void FishPetActivity::drawHatchReveal(const fishpet::AquariumLayout& layout) const {
  if (hatchSpecies_ >= fishpet::SpeciesCount) return;
  const int panelW = std::min(layout.tankW - 60, 300);
  const int panelH = 180;
  if (panelW < 120) return;
  const int px = layout.tankX + (layout.tankW - panelW) / 2;
  const int py = layout.waterTop + (layout.sandTop - layout.waterTop - panelH) / 2;

  renderer.fillRoundedRect(px, py, panelW, panelH, 12, Color::White);
  renderer.drawRoundedRect(px, py, panelW, panelH, 2, 12, true);

  const char* title = "Mystery Egg!";
  const int titleW = renderer.getTextWidth(UI_12_FONT_ID, title, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, px + (panelW - titleW) / 2, py + 12, title, true, EpdFontFamily::BOLD);

  const int dw = fishart::stageDisplayWidth(hatchSpecies_, pet_.growth);
  const int dh = fishart::stageDisplayHeight(hatchSpecies_, pet_.growth);
  int scale = 2;
  while (scale > 1 && (dw * scale > panelW - 40 || dh * scale > 92)) --scale;
  const int sx = px + (panelW - dw * scale) / 2;
  const int sy = py + 48 + (92 - dh * scale) / 2;
  fishart::drawStageSprite(renderer, hatchSpecies_, pet_.growth, static_cast<uint8_t>(animFrame_ & 1), sx, sy, scale,
                           false);

  const char* name = fishpet::speciesName(hatchSpecies_);
  const int nameW = renderer.getTextWidth(UI_12_FONT_ID, name, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, px + (panelW - nameW) / 2, py + panelH - 30, name, true, EpdFontFamily::BOLD);
}

void FishPetActivity::initActorsForLayout() {
  const fishpet::AquariumLayout layout =
      fishpet::computeAquariumLayout(renderer.getScreenWidth(), renderer.getScreenHeight(), false);
  const uint8_t mainSpecies = fishpet::hasSpecies(pet_) ? pet_.species : static_cast<uint8_t>(fishpet::Goldfish);
  const int dw = fishart::stageDisplayWidth(mainSpecies, pet_.growth);
  const int widthSpan = layout.tankW;
  const int heightSpan = layout.sandTop - layout.waterTop;

  fishX_ = layout.tankX + widthSpan / 2 - dw / 2;
  fishY_ = layout.waterTop + heightSpan * 42 / 100;
  fishVx_ = 10;
  fishVy_ = 4;

  shrimpX_ = layout.tankX + 70;
  snailX_ = layout.tankX + 180;
  bubbleY_ = layout.sandTop - 30;
  initCommunity();
  clampActorsToLayout();
}

void FishPetActivity::initGroup(GroupRuntime& group, const fishpet::RosterGroup& rosterGroup, uint8_t slot,
                                const fishpet::AquariumLayout& layout, unsigned long nowMs) {
  const fishpet::SpeciesProfile& profile = fishpet::speciesProfile(rosterGroup.species);
  const int sw = fishart::stageDisplayWidth(rosterGroup.species, pet_.growth);
  const int sh = fishart::stageDisplayHeight(rosterGroup.species, pet_.growth);
  const int fullMinY = layout.waterTop + 8;
  const int fullMaxY = std::max(fullMinY, layout.sandTop - sh - 4);
  const int padX = fishpet::groupHorizontalPadding(rosterGroup.kind);
  const int minX = layout.tankX + 8 + padX;
  const int maxX = std::max(minX, layout.tankX + layout.tankW - 8 - sw - padX);
  const int spanX = maxX - minX + 1;

  group.species = rosterGroup.species;
  group.count = rosterGroup.count;
  group.kind = rosterGroup.kind;
  group.x = minX + ((static_cast<int>(slot) * 97 + static_cast<int>(rosterGroup.species) * 41 + 17) % spanX);
  if (rosterGroup.kind == fishpet::GroupKind::BottomGrazer) {
    group.y = fullMaxY;
  } else {
    const int bandMinY = fullMinY + ((fullMaxY - fullMinY) * profile.minDepthPct + 50) / 100;
    const int bandMaxY = fullMinY + ((fullMaxY - fullMinY) * profile.maxDepthPct + 50) / 100;
    group.y = (bandMinY + bandMaxY) / 2;
  }
  const int direction = ((static_cast<int>(rosterGroup.species) + slot) & 1) ? 1 : -1;
  group.vx = direction * std::max(1, static_cast<int>(profile.speed));
  group.vy = (rosterGroup.kind == fishpet::GroupKind::BottomGrazer)
                 ? 0
                 : ((((static_cast<int>(rosterGroup.species) + slot) & 2) != 0) ? 1 : -1) *
                       std::max(1, static_cast<int>(profile.speed) / 3);
  group.bornMs = nowMs;
}

void FishPetActivity::initCommunity() {
  groupCount_ = 0;
  const fishpet::Roster roster = fishpet::buildRoster(pet_);
  const fishpet::AquariumLayout layout =
      fishpet::computeAquariumLayout(renderer.getScreenWidth(), renderer.getScreenHeight(), false);
  const unsigned long nowMs = millis();
  for (uint8_t i = 0; i < roster.count && i < fishpet::kMaxGroups; ++i) {
    initGroup(groups_[i], roster.groups[i], i, layout, nowMs);
    ++groupCount_;
  }
}

void FishPetActivity::syncCommunityToRoster() {
  const fishpet::Roster roster = fishpet::buildRoster(pet_);
  const fishpet::AquariumLayout layout =
      fishpet::computeAquariumLayout(renderer.getScreenWidth(), renderer.getScreenHeight(), false);
  const unsigned long nowMs = millis();
  GroupRuntime next[fishpet::kMaxGroups];
  uint8_t nextCount = 0;
  for (uint8_t i = 0; i < roster.count && nextCount < fishpet::kMaxGroups; ++i) {
    const fishpet::RosterGroup& rosterGroup = roster.groups[i];
    bool found = false;
    for (uint8_t old = 0; old < groupCount_; ++old) {
      if (groups_[old].species == rosterGroup.species) {
        next[nextCount] = groups_[old];
        next[nextCount].count = rosterGroup.count;
        next[nextCount].kind = rosterGroup.kind;
        found = true;
        break;
      }
    }
    if (!found) initGroup(next[nextCount], rosterGroup, nextCount, layout, nowMs);
    ++nextCount;
  }
  groupCount_ = nextCount;
  for (uint8_t i = 0; i < nextCount; ++i) groups_[i] = next[i];
  clampActorsToLayout();
}

void FishPetActivity::clampActorsToLayout() {
  const fishpet::AquariumLayout layout =
      fishpet::computeAquariumLayout(renderer.getScreenWidth(), renderer.getScreenHeight(), false);
  const uint8_t mainSpecies = fishpet::hasSpecies(pet_) ? pet_.species : static_cast<uint8_t>(fishpet::Goldfish);
  const int dw = fishart::stageDisplayWidth(mainSpecies, pet_.growth);
  const int dh = fishart::stageDisplayHeight(mainSpecies, pet_.growth);
  const int minX = layout.tankX + 8;
  const int maxX = std::max(minX, layout.tankX + layout.tankW - 8 - dw);
  const int minY = layout.waterTop + 8;
  const int maxY = std::max(minY, layout.sandTop - dh - 4);
  fishX_ = clampInt(fishX_, minX, maxX);
  fishY_ = clampInt(fishY_, minY, maxY);

  for (uint8_t i = 0; i < groupCount_; ++i) {
    GroupRuntime& group = groups_[i];
    const int sw = fishart::stageDisplayWidth(group.species, pet_.growth);
    const int sh = fishart::stageDisplayHeight(group.species, pet_.growth);
    const int padX = fishpet::groupHorizontalPadding(group.kind);
    const int groupMinX = layout.tankX + 8 + padX;
    const int groupMaxX = std::max(groupMinX, layout.tankX + layout.tankW - 8 - sw - padX);
    const int groupMinY = layout.waterTop + 8;
    const int groupMaxY = std::max(groupMinY, layout.sandTop - sh - 4);
    group.x = clampInt(group.x, groupMinX, groupMaxX);
    group.y = clampInt(group.y, groupMinY, groupMaxY);
  }

  const int crewMin = layout.tankX + 32;
  const int crewMax = layout.tankX + layout.tankW - 60;
  shrimpX_ = clampInt(shrimpX_, crewMin, std::max(crewMin, crewMax));
  snailX_ = clampInt(snailX_, crewMin, std::max(crewMin, crewMax));
  bubbleY_ = clampInt(bubbleY_, layout.waterTop + 12, std::max(layout.waterTop + 12, layout.sandTop - 20));
}

void FishPetActivity::updateCommunity(const fishpet::AquariumLayout& layout, unsigned long nowMs, bool awake) {
  if (!awake) return;
  auto bounce = [](int& pos, int& vel, int lo, int hi) {
    if (pos < lo) {
      pos = lo;
      vel = std::abs(vel);
    } else if (pos > hi) {
      pos = hi;
      vel = -std::abs(vel);
    }
  };
  for (uint8_t i = 0; i < groupCount_; ++i) {
    GroupRuntime& group = groups_[i];
    const fishpet::SpeciesProfile& profile = fishpet::speciesProfile(group.species);
    const int sw = fishart::stageDisplayWidth(group.species, pet_.growth);
    const int sh = fishart::stageDisplayHeight(group.species, pet_.growth);
    const int fullMinY = layout.waterTop + 8;
    const int fullMaxY = std::max(fullMinY, layout.sandTop - sh - 4);
    const int padX = fishpet::groupHorizontalPadding(group.kind);
    const int minX = layout.tankX + 8 + padX;
    const int maxX = std::max(minX, layout.tankX + layout.tankW - 8 - sw - padX);

    if (group.kind == fishpet::GroupKind::BottomGrazer) {
      // The whole Corydoras group follows the shared surface-trip cycle from
      // its creation time; on the sand it crawls horizontally as a pair.
      const uint32_t elapsed = static_cast<uint32_t>(nowMs - group.bornMs);
      const uint8_t depth = fishpet::coryDepthPercent(elapsed);
      group.y = fullMinY + ((fullMaxY - fullMinY) * static_cast<int>(depth) + 50) / 100;
      group.x += group.vx;
      bounce(group.x, group.vx, minX, maxX);
    } else if (group.species == fishpet::Pufferfish && pufferPuffFrames_ > 0) {
      // Hover in place while bloated before resuming normal swim.
      group.y = clampInt(group.y, fullMinY, fullMaxY);
    } else {
      const int bandMinY = fullMinY + ((fullMaxY - fullMinY) * profile.minDepthPct + 50) / 100;
      const int bandMaxY = fullMinY + ((fullMaxY - fullMinY) * profile.maxDepthPct + 50) / 100;
      group.x += group.vx;
      group.y += group.vy;
      bounce(group.x, group.vx, minX, maxX);
      bounce(group.y, group.vy, bandMinY, bandMaxY);
    }
    group.x = clampInt(group.x, layout.tankX + 8, std::max(layout.tankX + 8, layout.tankX + layout.tankW - 8 - sw));
    group.y = clampInt(group.y, fullMinY, fullMaxY);
  }
}

void FishPetActivity::updateActors() {
  const fishpet::AquariumLayout layout =
      fishpet::computeAquariumLayout(renderer.getScreenWidth(), renderer.getScreenHeight(), false);
  const uint8_t mainSpecies = fishpet::hasSpecies(pet_) ? pet_.species : static_cast<uint8_t>(fishpet::Goldfish);
  const int dw = fishart::stageDisplayWidth(mainSpecies, pet_.growth);
  const int dh = fishart::stageDisplayHeight(mainSpecies, pet_.growth);
  const int minX = layout.tankX + 8;
  const int maxX = std::max(minX, layout.tankX + layout.tankW - 8 - dw);
  const int minY = layout.waterTop + 8;
  const int maxY = std::max(minY, layout.sandTop - dh - 4);

  auto bounce = [](int& pos, int& vel, int lo, int hi) {
    if (pos < lo) {
      pos = lo;
      vel = std::abs(vel);
    } else if (pos > hi) {
      pos = hi;
      vel = -std::abs(vel);
    }
  };

  if (pet_.growth > fishpet::Egg) {
    if (sleeping_) {
      if (fishY_ < maxY) fishY_ = std::min(maxY, fishY_ + 6);
      fishX_ = clampInt(fishX_, minX, maxX);
      fishY_ = clampInt(fishY_, minY, maxY);
    } else {
      auto moveToward = [&](int tx, int ty) {
        const int cx = fishX_ + dw / 2;
        const int cy = fishY_ + dh / 2;
        const int dx = tx - cx;
        const int dy = ty - cy;
        const int stepX = (dx > 0) ? 10 : ((dx < 0) ? -10 : 0);
        const int stepY = (dy > 0) ? 6 : ((dy < 0) ? -6 : 0);
        fishX_ += stepX;
        fishY_ += stepY;
        if (dx != 0) fishVx_ = (dx > 0) ? 10 : -10;
        if (dy != 0) fishVy_ = (dy > 0) ? 4 : -4;
        return std::abs(dx) <= dw / 2 + 8 && std::abs(dy) <= dh / 2 + 8;
      };

      if (foodX_ >= 0) {
        foodY_ += 5;
        const bool eaten = moveToward(foodX_, foodY_);
        if (eaten || foodY_ > layout.sandTop - 8) {
          foodX_ = foodY_ = -1;
        }
      } else if (toyX_ >= 0) {
        const bool caught = moveToward(toyX_, toyY_);
        if (caught) {
          toyX_ = toyY_ = -1;
          heartFrames_ = 4;
        }
      } else {
        fishX_ += fishVx_;
        fishY_ += fishVy_;
        // Drift back toward the species' preferred depth band when idle.
        const fishpet::SpeciesProfile& profile = fishpet::speciesProfile(mainSpecies);
        const int bandMinY = minY + ((maxY - minY) * profile.minDepthPct + 50) / 100;
        const int bandMaxY = minY + ((maxY - minY) * profile.maxDepthPct + 50) / 100;
        if (fishY_ < bandMinY)
          fishY_ += 2;
        else if (fishY_ > bandMaxY)
          fishY_ -= 2;
      }
      bounce(fishX_, fishVx_, minX, maxX);
      bounce(fishY_, fishVy_, minY, maxY);
    }
  }

  updateCommunity(layout, millis(), !sleeping_);

  // Trigger pufferfish bloat when startled by close main-fish pass or periodic puff.
  if (!sleeping_ && pet_.growth > fishpet::Egg && pufferPuffFrames_ == 0 && pufferCooldown_ == 0) {
    const int mainCx = fishX_ + dw / 2;
    const int mainCy = fishY_ + dh / 2;
    bool startled = (animFrame_ % 22) == 5;
    if (!startled) {
      for (uint8_t i = 0; i < groupCount_; ++i) {
        if (groups_[i].species != fishpet::Pufferfish) continue;
        const int pw = fishart::stageDisplayWidth(fishpet::Pufferfish, pet_.growth);
        const int ph = fishart::stageDisplayHeight(fishpet::Pufferfish, pet_.growth);
        const int pcx = groups_[i].x + pw / 2;
        const int pcy = groups_[i].y + ph / 2;
        if (std::abs(mainCx - pcx) < 52 && std::abs(mainCy - pcy) < 42) {
          startled = true;
        }
        break;
      }
    }
    if (startled) pufferPuffFrames_ = 5;
  }

  const int shrimpMin = layout.tankX + 54;
  const int shrimpMax = std::min(layout.tankX + layout.tankW - 60, layout.tankX + 200);
  shrimpX_ += shrimpVx_;
  bounce(shrimpX_, shrimpVx_, shrimpMin, std::max(shrimpMin, shrimpMax));

  if ((animFrame_ & 1) == 0) {
    const int snailMin = layout.tankX + 180;
    const int snailMax = layout.tankX + layout.tankW - 110;
    snailX_ += snailVx_;
    bounce(snailX_, snailVx_, snailMin, std::max(snailMin, snailMax));
  }

  bubbleY_ -= 20;
  if (bubbleY_ < layout.waterTop + 12) bubbleY_ = layout.sandTop - 30;
}

std::string FishPetActivity::toolStatusWithXp(const fishpet::ToolResult& result) const {
  std::string msg = result.message ? result.message : "";
  if (!result.effective) return msg;
  if (result.xpAwarded) {
    msg += " +1 XP";
  } else if (result.xpDailyCapReached) {
    msg += " (XP max today)";
  } else if (result.xpCooldownActive && result.xpReadyInSec > 0) {
    char suffix[40];
    const unsigned mins = (result.xpReadyInSec + 59U) / 60U;
    std::snprintf(suffix, sizeof(suffix), " (XP in %um)", mins);
    msg += suffix;
  }
  return msg;
}

void FishPetActivity::activateTool(int idx) {
  const unsigned long now = millis();
  lastInputAt_ = now;
  syncElapsed(true);

  if (idx == fishpet::Eggs) {
    hatchEgg();
    return;
  }

  if (idx == fishpet::Fresh) {
    promptStartFresh();
    return;
  }

  if (idx == fishpet::Light) {
    lightOn_ = !lightOn_;
    statusMsg_ = lightOn_ ? "Tank light ON" : "Tank light OFF";
    statusUntil_ = now + kStatusMs;
    if (milestoneSave_) saveStateNow();
    requestUpdate();
    return;
  }

  if (idx == fishpet::Sleep) {
    pet_.sleepMode = fishpet::cycleSleepMode(pet_.sleepMode);
    sleeping_ = pet_.sleepMode != fishpet::SleepOff;
    lightOn_ = !sleeping_;
    foodX_ = foodY_ = toyX_ = toyY_ = -1;
    heartFrames_ = 0;
    filterFrames_ = 0;
    cleanFrames_ = 0;
    pufferPuffFrames_ = 0;
    pufferCooldown_ = 0;
    switch (pet_.sleepMode) {
      case fishpet::SleepOff:
        statusMsg_ = "Awake (Sleep Screen OFF)";
        break;
      case fishpet::SleepStatic:
        statusMsg_ = "Sleep Screen: Static (ON)";
        break;
      case fishpet::Sleep30m:
        statusMsg_ = "Live Sleep Screen: 30m";
        break;
      case fishpet::Sleep60m:
        statusMsg_ = "Live Sleep Screen: 1h";
        break;
      default:
        statusMsg_ = "Awake (Sleep Screen OFF)";
        break;
    }
    statusUntil_ = now + kMilestoneStatusMs;
    dirty_ = true;
    saveStateNow();
    requestUpdate();
    return;
  }

  const fishpet::AquariumLayout layout =
      fishpet::computeAquariumLayout(renderer.getScreenWidth(), renderer.getScreenHeight(), false);
  const int dw = fishart::stageDisplayWidth(pet_.species, pet_.growth);
  const int dh = fishart::stageDisplayHeight(pet_.species, pet_.growth);

  const uint8_t beforeGrowth = pet_.growth;
  const uint8_t beforeRank = fishpet::rankForCare(pet_.carePoints);
  const fishpet::ToolResult result = fishpet::applyTool(pet_, idx, currentEpoch());

  if (result.effective) {
    dirty_ = true;
    if (idx == fishpet::Filter) filterFrames_ = 4;
    if (idx == fishpet::Clean) cleanFrames_ = 4;
    if ((idx == fishpet::Clean || idx == fishpet::Filter || idx == fishpet::Play) && !sleeping_ &&
        pet_.growth > fishpet::Egg && pufferCooldown_ == 0) {
      pufferPuffFrames_ = 5;
    }
    if ((idx == fishpet::Feed || idx == fishpet::Play) && sleeping_) {
      sleeping_ = false;
      lightOn_ = true;
      if (fishVx_ == 0) fishVx_ = 10;
      if (fishVy_ == 0) fishVy_ = 4;
    }

    if (idx == fishpet::Feed) {
      const int spawnX = (fishVx_ >= 0) ? (fishX_ + dw + 8) : (fishX_ - 16);
      foodX_ = clampInt(spawnX, layout.tankX + 12, layout.tankX + layout.tankW - 12);
      foodY_ = layout.waterTop + 6;
    } else if (idx == fishpet::Play) {
      const int fishCenterX = fishX_ + dw / 2;
      const int tankMid = layout.tankX + layout.tankW / 2;
      toyX_ = (fishCenterX < tankMid) ? (layout.tankX + layout.tankW - 96) : (layout.tankX + 96);
      toyX_ = clampInt(toyX_, layout.tankX + 20, layout.tankX + layout.tankW - 20);
      const int minToyY = layout.waterTop + 24;
      const int maxToyY = std::max(minToyY, layout.sandTop - dh - 16);
      toyY_ = clampInt(layout.waterTop + 90, minToyY, maxToyY);
      fishVx_ = (toyX_ >= fishCenterX) ? 10 : -10;
      fishVy_ = (toyY_ >= fishY_ + dh / 2) ? 4 : -4;
    }
  }

  const bool milestone = announceIfMilestone(beforeGrowth, beforeRank);
  if (!milestone) {
    statusMsg_ = toolStatusWithXp(result);
    statusUntil_ = now + kStatusMs;
  }

  if (milestone || milestoneSave_) saveStateNow();
  requestUpdate();
}

void FishPetActivity::drawBar(int x, int y, int w, const char* label, uint8_t val) const {
  renderer.drawText(UI_10_FONT_ID, x, y, label, true, EpdFontFamily::BOLD);
  char pct[16];
  std::snprintf(pct, sizeof(pct), "%u%%", unsigned(val));
  const int pw = renderer.getTextWidth(UI_10_FONT_ID, pct, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, x + w - pw, y, pct, true, EpdFontFamily::BOLD);

  const int barY = y + 27;
  const int barH = 12;
  renderer.drawRect(x, barY, w, barH, 1, true);
  const int fillW = (std::max(0, w - 4) * int(val)) / 100;
  if (fillW > 0) renderer.fillRect(x + 2, barY + 2, fillW, barH - 4, true);
}

void FishPetActivity::drawToolbar(const fishpet::AquariumLayout& layout) {
  const int innerX = layout.innerX;
  const int innerW = layout.innerW;
  const int toolY = layout.toolbarY;
  const int toolH = layout.toolbarH;
  const int slotW = innerW / fishpet::ToolCount;
  renderer.fillRect(innerX, toolY + toolH, innerW, 2, true);
  for (int i = 0; i < fishpet::ToolCount; ++i) {
    const int sx = innerX + i * slotW;
    const bool selected = (i == toolIdx_);
    if (selected) renderer.fillRect(sx + 2, toolY + 2, slotW - 4, toolH - 4, true);
    if (i > 0) renderer.fillRect(sx, toolY, 1, toolH, true);
    const bool fg = !selected;
    const fishart::PackedSprite* icon = nullptr;
    switch (i) {
      case 0:
        icon = &fishart::kIconFeed;
        break;
      case 1:
        icon = &fishart::kIconClean;
        break;
      case 2:
        icon = &fishart::kIconFilter;
        break;
      case 3:
        icon = &fishart::kIconMed;
        break;
      case 4:
        icon = &fishart::kIconHeart;
        break;
      case 5:
        icon = &fishart::kIconLight;
        break;
      case 6:
        icon = &fishart::kIconSleep;
        break;
      default:
        break;
    }
    if (i == fishpet::Eggs) {
      // Cracked egg glyph for the reading-reward blind box.
      const int ix = sx + (slotW - 18) / 2;
      const int iy = toolY + (toolH - 22) / 2;
      renderer.drawRoundedRect(ix, iy, 18, 22, 2, 9, fg);
      renderer.drawLine(ix + 6, iy + 8, ix + 10, iy + 11, 1, fg);
      renderer.drawLine(ix + 10, iy + 11, ix + 7, iy + 14, 1, fg);
      if (pet_.eggCount > 0) {
        char badge[4];
        std::snprintf(badge, sizeof(badge), "%u", unsigned(pet_.eggCount));
        const int badgeW = renderer.getTextWidth(UI_10_FONT_ID, badge, EpdFontFamily::BOLD);
        renderer.drawText(UI_10_FONT_ID, sx + slotW - badgeW - 2, toolY + 2, badge, fg, EpdFontFamily::BOLD);
      }
    } else if (i == fishpet::Fresh) {
      // Egg + plus glyph for starting a fresh tank.
      const int ix = sx + (slotW - 20) / 2;
      const int iy = toolY + (toolH - 24) / 2;
      renderer.drawRoundedRect(ix, iy, 20, 24, 2, 10, fg);
      renderer.drawLine(ix + 10, iy + 5, ix + 10, iy + 19, 2, fg);
      renderer.drawLine(ix + 4, iy + 12, ix + 16, iy + 12, 2, fg);
    } else if (icon) {
      const int ix = sx + (slotW - icon->width) / 2;
      const int iy = toolY + (toolH - icon->height) / 2;
      fishart::drawPackedSprite(renderer, *icon, ix, iy, 1, false, fg);
    }
  }
}

void FishPetActivity::drawSpeciesChooser() {
  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  renderer.clearScreen(0xFF);

  renderer.drawText(UI_12_FONT_ID, 20, 36, "Choose Your Fish", true, EpdFontFamily::BOLD);
  char subtitle[96];
  fitTextToBuffer(renderer, UI_10_FONT_ID, "Same species for life. Care grows it from Egg to Elder.", W - 40,
                  EpdFontFamily::REGULAR, subtitle, sizeof(subtitle));
  renderer.drawText(UI_10_FONT_ID, 20, 68, subtitle, true);

  const int cardX = 20;
  const int cardW = W - 40;
  const int gap = 8;
  const int top = 104;
  const int maxCardH = 140;
  const int availableH = H - top - 84;
  const int cardH = std::max(96, std::min(maxCardH, (availableH - 3 * gap) / 4));

  for (int i = 0; i < fishpet::kStarterSpeciesCount; ++i) {
    const int y = top + i * (cardH + gap);
    const bool selected = (i == speciesChoiceIdx_);
    renderer.drawRect(cardX, y, cardW, cardH, selected ? 3 : 1, true);
    if (selected) renderer.fillRect(cardX, y, 8, cardH, true);

    const fishart::StageSprite& preview = fishart::stageSprite(static_cast<uint8_t>(i), fishpet::Adult, 0);
    const int previewScale = 2;
    const int previewX = cardX + 16 + (108 - preview.width * previewScale) / 2;
    const int previewY = y + (cardH - preview.height * previewScale) / 2;
    fishart::drawStageSprite(renderer, static_cast<uint8_t>(i), fishpet::Adult, 0, previewX, previewY, previewScale,
                             false);

    renderer.drawText(UI_12_FONT_ID, cardX + 134, y + 30, fishpet::speciesName(static_cast<uint8_t>(i)), true,
                      EpdFontFamily::BOLD);
    char desc[96];
    fitTextToBuffer(renderer, UI_10_FONT_ID, kStarterDescriptions[i], cardW - 150, EpdFontFamily::REGULAR, desc,
                    sizeof(desc));
    renderer.drawText(UI_10_FONT_ID, cardX + 134, y + 66, desc, true);

    if (selected) {
      const int pillX = cardX + cardW - 86;
      renderer.fillRoundedRect(pillX, y + 18, 66, 24, 8, Color::Black);
      renderer.drawText(UI_10_FONT_ID, pillX + 18, y + 23, "PICK", false, EpdFontFamily::BOLD);
    }
  }

  const auto labels = mappedInput.mapLabels("Back", "Pick", "Prev", "Next");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void FishPetActivity::render(RenderLock&&) {
  if (choosingSpecies_) {
    drawSpeciesChooser();
    presentFrame();
    return;
  }

  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const fishpet::AquariumLayout layout = fishpet::computeAquariumLayout(W, H, false);
  renderer.clearScreen(0xFF);

  GUI.drawDisplayStatusBar(renderer, UITheme::getHeaderRect(renderer, 0).y);
  renderer.drawText(UI_12_FONT_ID, 20, 30, "Virtual Aquarium", true, EpdFontFamily::BOLD);
  char header[48];
  std::snprintf(header, sizeof(header), "%s | %s", fishpet::speciesName(pet_.species),
                fishpet::growthName(pet_.growth));
  char fittedHeader[48];
  fitTextToBuffer(renderer, UI_10_FONT_ID, header, W - 200, EpdFontFamily::BOLD, fittedHeader, sizeof(fittedHeader));
  const int headerW = renderer.getTextWidth(UI_10_FONT_ID, fittedHeader, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, W - 20 - headerW, 36, fittedHeader, true, EpdFontFamily::BOLD);
  fishpet::drawGrowthPips(renderer, 20, 52, pet_.growth);

  const uint8_t rank = fishpet::rankForCare(pet_.carePoints);
  const fishpet::AquariumCrew crew{shrimpX_, shrimpVx_, snailX_, snailVx_};
  fishpet::drawAquariumEnvironment(renderer, layout, pet_, rank, animFrame_, lightOn_, crew, fishX_, fishY_);
  drawToolbar(layout);

  auto drawBubble = [&](int bx, int by, int diameter) {
    renderer.fillRoundedRect(bx, by, diameter, diameter, diameter / 2, Color::Black);
    if (diameter >= 6) {
      renderer.fillRoundedRect(bx + 2, by + 2, diameter - 4, diameter - 4, (diameter - 4) / 2, Color::White);
    }
  };

  const int dw = fishart::stageDisplayWidth(pet_.species, pet_.growth);
  const int dh = fishart::stageDisplayHeight(pet_.species, pet_.growth);

  if (pet_.growth > fishpet::Egg) {
    const int bx = fishX_ + (fishVx_ > 0 ? dw - 8 : 2);
    drawBubble(bx, bubbleY_, 8);
    drawBubble(clampInt(bx + 6, layout.tankX + 8, layout.tankX + layout.tankW - 16),
               std::max(layout.waterTop + 10, bubbleY_ - 26), 6);
  }
  if (foodX_ >= 0 && foodY_ >= 0) {
    const int drift = (animFrame_ & 1) ? 2 : -2;
    renderer.fillRect(foodX_ - 2 + drift, foodY_ - 2, 5, 5, true);
    renderer.fillRect(foodX_ + 8 - drift, foodY_ - 10, 4, 4, true);
    renderer.fillRect(foodX_ - 6 - drift, foodY_ - 16, 3, 3, true);
  }
  if (toyX_ >= 0 && toyY_ >= 0) {
    renderer.fillRoundedRect(toyX_ - 7, toyY_ - 7, 14, 14, 7, Color::Black);
    renderer.fillRoundedRect(toyX_ - 4, toyY_ - 4, 8, 8, 4, Color::White);
  }
  if (filterFrames_ > 0) {
    const int range = std::max(40, layout.sandTop - layout.waterTop - 80);
    for (int i = 0; i < 6; ++i) {
      const int bx = clampInt(layout.tankX + 36 + i * 68 + (((animFrame_ + i) & 1) ? 4 : -4), layout.tankX + 10,
                              layout.tankX + layout.tankW - 18);
      const int by = layout.sandTop - 24 - ((animFrame_ * 28 + i * 47) % range);
      drawBubble(bx, by, 5 + ((i & 1) ? 3 : 0));
    }
  }
  if (cleanFrames_ > 0) {
    static constexpr int kCleanSparkX[5] = {72, 168, 254, 336, 396};
    static constexpr int kCleanSparkY[5] = {68, 134, 84, 152, 92};
    for (int i = 0; i < 5; ++i) {
      if (((i + animFrame_) & 1) != 0) continue;
      const int sx = clampInt(layout.tankX + kCleanSparkX[i], layout.tankX + 14, layout.tankX + layout.tankW - 14);
      const int sy = clampInt(layout.waterTop + kCleanSparkY[i], layout.waterTop + 14, layout.sandTop - 14);
      renderer.drawLine(sx - 5, sy, sx + 5, sy, 2, true);
      renderer.drawLine(sx, sy - 5, sx, sy + 5, 2, true);
    }
  }

  // Main fish (egg rests on sand; fry and older stages swim in the same species).
  const bool puffedNow = pufferPuffFrames_ > 0;
  if (pet_.growth == fishpet::Egg) {
    const int ex = layout.tankX + layout.tankW / 2 - dw / 2;
    const int ey = layout.sandTop - dh + 4;
    fishpet::drawTankFish(renderer, pet_, pet_.species, ex, ey, 1, animFrame_, false);
  } else {
    fishpet::drawTankFish(renderer, pet_, pet_.species, fishX_, fishY_, fishVx_, animFrame_, puffedNow);
  }

  for (uint8_t gi = 0; gi < groupCount_; ++gi) {
    const GroupRuntime& group = groups_[gi];
    fishpet::drawTankFishGroup(renderer, pet_, group.species, group.count, group.kind, group.x, group.y, group.vx,
                               animFrame_, layout, puffedNow);
  }

  // Behavior indicators.
  if (sleeping_ && pet_.growth > fishpet::Egg) {
    renderer.drawText(UI_10_FONT_ID, fishX_ + dw + 2, fishY_ - 24, "Zzz", true, EpdFontFamily::BOLD);
  } else if (heartFrames_ > 0) {
    const int floatY =
        std::max(layout.waterTop + 6, fishY_ - fishart::kIconFloatingHeart.height - 6 - (4 - heartFrames_) * 5);
    const int swayX = ((animFrame_ & 1) ? 2 : -2);
    fishart::drawPackedSprite(renderer, fishart::kIconFloatingHeart,
                              fishX_ + (dw - fishart::kIconFloatingHeart.width) / 2 + swayX, floatY, 1, false, true);
  } else if (pet_.sick && !sleeping_) {
    renderer.drawText(UI_10_FONT_ID, fishX_ + dw + 4, fishY_ - 24, "!", true, EpdFontFamily::BOLD);
  }

  if (celebrateFrames_ > 0) {
    static const int kSparkX[6] = {-34, 30, -42, 38, -12, 16};
    static const int kSparkY[6] = {-20, -26, 0, 4, -30, 24};
    const int fishCx = ((pet_.growth == fishpet::Egg) ? (layout.tankX + layout.tankW / 2) : (fishX_ + dw / 2));
    const int fishCy = ((pet_.growth == fishpet::Egg) ? (layout.sandTop - dh / 2) : (fishY_ + dh / 2));
    for (int i = 0; i < 6; ++i) {
      if (((i + animFrame_) & 1) != 0) continue;
      const int sx = clampInt(fishCx + kSparkX[i], layout.tankX + 12, layout.tankX + layout.tankW - 12);
      const int sy = clampInt(fishCy + kSparkY[i], layout.waterTop + 10, layout.sandTop - 10);
      renderer.drawLine(sx - 4, sy, sx + 4, sy, 2, true);
      renderer.drawLine(sx, sy - 4, sx, sy + 4, 2, true);
    }
  }

  if (!statusMsg_.empty()) {
    char fittedStatus[128];
    fitTextToBuffer(renderer, UI_10_FONT_ID, statusMsg_.c_str(), layout.innerW - 40, EpdFontFamily::BOLD, fittedStatus,
                    sizeof(fittedStatus));
    const int tw = renderer.getTextWidth(UI_10_FONT_ID, fittedStatus, EpdFontFamily::BOLD) + 20;
    renderer.fillRoundedRect(layout.tankX + 14, layout.waterTop + 12, tw, 28, 6, Color::Black);
    renderer.drawText(UI_10_FONT_ID, layout.tankX + 24, layout.waterTop + 16, fittedStatus, false, EpdFontFamily::BOLD);
  }
  if (hatchFrames_ > 0) drawHatchReveal(layout);

  const char* mood = pet_.sick ? "SICK!" : (sleeping_ ? "SLEEP" : (pet_.happy >= 60 ? "HAPPY" : "BORED"));
  char footer[80];
  std::snprintf(footer, sizeof(footer), "[ %s ]  [ ALGAE: %u%% ]  [ RANK %u ]", mood, unsigned(pet_.algae),
                unsigned(rank));
  fishpet::drawTankFooter(renderer, layout, footer);

  const int colW = (W - 48 - 20) / 3;
  drawBar(24, layout.statsY, colW, "Hunger", pet_.hunger);
  drawBar(24 + colW + 10, layout.statsY, colW, "Happy", pet_.happy);
  drawBar(24 + 2 * (colW + 10), layout.statsY, colW, "Clean", static_cast<uint8_t>(100 - pet_.algae));

  char info1[128];
  const bool mainIsBetta = pet_.species == fishpet::Betta;
  const uint32_t nextGrowthXp = fishpet::nextGrowthXp(pet_.growth);
  if (pet_.growth < fishpet::Elder && nextGrowthXp > 0) {
    std::snprintf(info1, sizeof(info1), "Rank %u | XP %lu/%lu | Next: %s", unsigned(rank),
                  static_cast<unsigned long>(pet_.carePoints), static_cast<unsigned long>(nextGrowthXp),
                  fishpet::growthName(static_cast<uint8_t>(pet_.growth + 1)));
  } else if (rank < fishpet::kMaxTankRank) {
    const uint32_t nextRankXp = fishpet::nextRankXp(rank);
    if (nextRankXp > pet_.carePoints) {
      const char* nextUnlock = fishpet::nextRankUnlockLabel(rank, mainIsBetta);
      std::snprintf(info1, sizeof(info1), "Rank %u | XP %lu/%lu | Next: %s", unsigned(rank),
                    static_cast<unsigned long>(pet_.carePoints), static_cast<unsigned long>(nextRankXp),
                    nextUnlock ? nextUnlock : "");
    } else {
      std::snprintf(info1, sizeof(info1), "Rank %u | XP %lu | Next: Rank %u", unsigned(rank),
                    static_cast<unsigned long>(pet_.carePoints), unsigned(rank + 1));
    }
  } else {
    std::snprintf(info1, sizeof(info1), "Rank %u | XP %lu | Tank complete", unsigned(rank),
                  static_cast<unsigned long>(pet_.carePoints));
  }
  char fittedInfo1[96];
  fitTextToBuffer(renderer, UI_10_FONT_ID, info1, W - 48, EpdFontFamily::REGULAR, fittedInfo1, sizeof(fittedInfo1));
  renderer.drawText(UI_10_FONT_ID, 24, layout.infoY, fittedInfo1, true);

  const uint64_t nowSec = currentEpoch();
  const uint32_t today = nowSec ? static_cast<uint32_t>(nowSec / 86400ULL) : 0;
  const uint8_t toolXpUsed = (nowSec != 0 && pet_.toolXpDay == today) ? pet_.toolXpToday : 0;
  char age[24];
  formatAge(pet_.ageMinutes, age, sizeof(age));
  char info2[96];
  std::snprintf(info2, sizeof(info2), "Tool XP %u/%u | Age %s | Sleep: %s", unsigned(toolXpUsed),
                unsigned(fishpet::kDailyToolXpCap), age, fishpet::sleepModeLabel(pet_.sleepMode));
  char fittedInfo2[96];
  fitTextToBuffer(renderer, UI_10_FONT_ID, info2, W - 48, EpdFontFamily::REGULAR, fittedInfo2, sizeof(fittedInfo2));
  renderer.drawText(UI_10_FONT_ID, 24, layout.infoY + 18, fittedInfo2, true);

  char eggHint[20];
  const char* toolHint = fishpet::toolName(toolIdx_);
  if (toolIdx_ == fishpet::Eggs) {
    std::snprintf(eggHint, sizeof(eggHint), "Eggs (%u)", unsigned(pet_.eggCount));
    toolHint = eggHint;
  }
  const auto labels = mappedInput.mapLabels("Exit", toolHint, "Prev", "Next");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  presentFrame();
}

void FishPetActivity::presentFrame() {
  // The aquarium is a live animation: never interrupt it with a HALF/FULL
  // waveform. Partial FAST updates only, including entry, Clean and pause.
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void FishPetActivity::loop() {
  using B = MappedInputManager::Button;
  const unsigned long now = millis();

  if (now < ignoreInputUntil_) return;

  if (mappedInput.wasReleased(B::Back)) {
    finish();
    return;
  }

  if (choosingSpecies_) {
    bool prev =
        mappedInput.wasReleased(B::Left) || mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack);
    bool next = mappedInput.wasReleased(B::Right) || mappedInput.wasReleased(B::Down) ||
                mappedInput.wasReleased(B::PageForward);
    if (prev) {
      speciesChoiceIdx_ = (speciesChoiceIdx_ + fishpet::kStarterSpeciesCount - 1) % fishpet::kStarterSpeciesCount;
      lastInputAt_ = now;
      requestUpdate();
      return;
    }
    if (next) {
      speciesChoiceIdx_ = (speciesChoiceIdx_ + 1) % fishpet::kStarterSpeciesCount;
      lastInputAt_ = now;
      requestUpdate();
      return;
    }
    if (mappedInput.wasReleased(B::Confirm)) {
      lastInputAt_ = now;
      selectSpecies(speciesChoiceIdx_);
      return;
    }
    return;
  }

  const bool anyNav = mappedInput.wasReleased(B::Left) || mappedInput.wasReleased(B::Up) ||
                      mappedInput.wasReleased(B::PageBack) || mappedInput.wasReleased(B::Right) ||
                      mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageForward) ||
                      mappedInput.wasReleased(B::Confirm);
  if (anyNav) {
    lastInputAt_ = now;
    if (paused_) {
      paused_ = false;
      statusMsg_.clear();
      statusUntil_ = 0;
      lastSyncAt_ = now;
      syncElapsed(true);
      if (milestoneSave_) saveStateNow();
      requestUpdate();
      return;
    }
  }
  if (mappedInput.wasReleased(B::Left) || mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack)) {
    toolIdx_ = (toolIdx_ + fishpet::ToolCount - 1) % fishpet::ToolCount;
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(B::Right) || mappedInput.wasReleased(B::Down) ||
      mappedInput.wasReleased(B::PageForward)) {
    toolIdx_ = (toolIdx_ + 1) % fishpet::ToolCount;
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(B::Confirm)) {
    activateTool(toolIdx_);
    return;
  }

  if (!paused_ && (now - lastSyncAt_ >= 1000UL)) {
    lastSyncAt_ = now;
    const bool changed = syncElapsed(true);
    if (milestoneSave_) saveStateNow();
    if (changed) requestUpdate();
  }

  const bool effectActive = (foodX_ >= 0) || (toyX_ >= 0) || (heartFrames_ > 0) || (celebrateFrames_ > 0) ||
                            (filterFrames_ > 0) || (cleanFrames_ > 0) || (hatchFrames_ > 0);
  if (!paused_ && (now - lastInputAt_ >= kPauseAfterMs) && !effectActive) {
    paused_ = true;
    statusMsg_ = "Paused (press any key)";
    statusUntil_ = 0;
    saveStateNow();
    requestUpdate();
    return;
  }
  if (paused_) return;

  if (!statusMsg_.empty() && statusUntil_ != 0 && now >= statusUntil_) {
    statusMsg_.clear();
    statusUntil_ = 0;
    requestUpdate();
  }

  if (dirty_ && (now - lastSaveAt_ >= kSaveDebounceMs)) {
    saveStateNow();
  }

  const bool activeAnim = effectActive || (now - lastInputAt_ < kActiveWindowMs);
  const unsigned long stepMs =
      effectActive ? kActiveStepMs : (sleeping_ ? kSleepStepMs : (activeAnim ? kActiveStepMs : kIdleStepMs));
  if (now - lastStepAt_ >= stepMs) {
    lastStepAt_ = now;
    ++animFrame_;
    if (heartFrames_ > 0) --heartFrames_;
    if (filterFrames_ > 0) --filterFrames_;
    if (cleanFrames_ > 0) --cleanFrames_;
    if (pufferPuffFrames_ > 0) {
      --pufferPuffFrames_;
      if (pufferPuffFrames_ == 0) pufferCooldown_ = 8;
    } else if (pufferCooldown_ > 0) {
      --pufferCooldown_;
    }
    if (celebrateFrames_ > 0) {
      --celebrateFrames_;
    }
    if (hatchFrames_ > 0) {
      --hatchFrames_;
    }
    updateActors();
    requestUpdate();
  }
}
