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

#include "FishPetRareSprites.h"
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
constexpr unsigned long kTankMenuHoldMs = 800UL;

const char* const kStarterDescriptions[fishpet::kStarterSpeciesCount] = {
    "Round body, twin fan tail",
    "Slim body, spotted fan tail",
    "Flowing halfmoon veil fins",
    "Plump body, vertical bars",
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
  rareRevealFrames_ = 0;
  rareRevealItem_ = fishpet::RareUnset;
  tankMenu_.clear();
  tankMenuHoldHandled_ = false;
  manualFullRefresh_ = false;
  showingTankInfo_ = false;
  showingBadges_ = false;
  showingRarePreview_ = false;
  badgeCursor_ = 0;
  badgePopupMask_ = 0;
  badgePopupFrames_ = 0;
  statsSnap_ = fishpet::ReadingStatsSnapshot{};
  eggProgressBooks_ = 0;
  eggCadenceBooks_ = fishpet::kBooksPerMysteryEgg;
  eggsFull_ = false;
  statusMsg_.clear();
  statusUntil_ = 0;

  loadState();
  choosingSpecies_ = !fishpet::hasSpecies(pet_);
  if (choosingSpecies_) speciesChoiceIdx_ = 0;

  uint32_t completedBooks = 0;
  uint8_t newEggs = 0;
  uint8_t newBadges = 0;
  uint16_t newBadgeMask = 0;
  if (!choosingSpecies_) {
    const uint8_t eggFlagsBefore = pet_.eggFlags;
    const uint32_t booksBefore = pet_.lastBooksCount;
    newEggs = fishpet::collectReadingEggs(pet_, &completedBooks);
    newBadges = fishpet::collectReadingBadges(pet_, &newBadgeMask, &statsSnap_);
    if (newBadges > 0 || newEggs > 0 || pet_.eggFlags != eggFlagsBefore || pet_.lastBooksCount != booksBefore) {
      dirty_ = true;
    }
  } else {
    statsSnap_ = fishpet::loadReadingStatsSnapshot();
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
  if (newBadges > 0) {
    badgePopupMask_ = newBadgeMask;
    badgePopupFrames_ = 6;
    statusMsg_ = (newBadges == 1) ? "Badge unlocked! Special Egg!" : "Badges unlocked! Special Eggs!";
    statusUntil_ = std::max(statusUntil_, millis() + kMilestoneStatusMs);
  } else if (newEggs > 0) {
    if (statusMsg_.empty()) {
      statusMsg_ = (newEggs == 1) ? "Mystery Egg earned!" : "Mystery Eggs earned!";
    } else {
      statusMsg_ += (newEggs == 1) ? " + Egg!" : " + Eggs!";
    }
    statusUntil_ = std::max(statusUntil_, millis() + kMilestoneStatusMs);
  }
  refreshEggStatus(completedBooks);
  requestUpdate(true);
}

void FishPetActivity::onExit() {
  tankMenu_.clear();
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
  uint32_t completedBooks = 0;
  const uint8_t newEggs = fishpet::collectReadingEggs(pet_, &completedBooks);
  initActorsForLayout();
  statusMsg_ = std::string(fishpet::speciesName(pet_.species)) + " is ready!";
  if (newEggs > 0) statusMsg_ += (newEggs == 1) ? " Mystery Egg!" : " Mystery Eggs!";
  statusUntil_ = millis() + kStatusMs;
  refreshEggStatus(completedBooks);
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
  const uint8_t cadenceIndex = fishpet::eggCadenceIndex(pet_);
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
  rareRevealFrames_ = 0;
  rareRevealItem_ = fishpet::RareUnset;
  badgePopupFrames_ = 0;
  badgePopupMask_ = 0;
  showingBadges_ = false;
  showingRarePreview_ = false;
  badgeCursor_ = 0;
  fishpet::resetReadingEggs(pet_);
  fishpet::setEggCadence(pet_, cadenceIndex);
  eggProgressBooks_ = 0;
  eggCadenceBooks_ = fishpet::eggCadenceBooks(pet_);
  eggsFull_ = false;
  tankMenuHoldHandled_ = false;
  statusMsg_.clear();
  statusUntil_ = 0;
  const unsigned long now = millis();
  lastStepAt_ = lastInputAt_ = lastSyncAt_ = lastSaveAt_ = now;
  groupCount_ = 0;
}

void FishPetActivity::hatchEgg() {
  if (pet_.eggCount == 0) {
    char msg[64];
    std::snprintf(msg, sizeof(msg), "No eggs yet - %u/%u books", unsigned(eggProgressBooks_),
                  unsigned(eggCadenceBooks_));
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
    uint32_t completedBooks = 0;
    fishpet::collectReadingEggs(pet_, &completedBooks);
    refreshEggStatus(completedBooks);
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
  uint32_t completedBooks = 0;
  fishpet::collectReadingEggs(pet_, &completedBooks);
  refreshEggStatus(completedBooks);
  syncCommunityToRoster();
  dirty_ = true;
  saveStateNow();
  requestUpdate();
}

void FishPetActivity::drawHatchReveal(const fishpet::AquariumLayout& layout) const {
  if (hatchSpecies_ >= fishpet::SpeciesCount) return;
  const int panelW = std::min(layout.tankW - 60, 300);
  const int panelH = 196;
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
  const int sy = py + 44 + (96 - dh * scale) / 2;
  fishart::drawStageSprite(renderer, hatchSpecies_, pet_.growth, static_cast<uint8_t>(animFrame_ & 1), sx, sy, scale,
                           false);

  const char* name = fishpet::speciesName(hatchSpecies_);
  const int nameW = renderer.getTextWidth(UI_12_FONT_ID, name, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, px + (panelW - nameW) / 2, py + panelH - 40, name, true, EpdFontFamily::BOLD);
}

void FishPetActivity::drawTankInfoOverlay(const fishpet::AquariumLayout& layout) const {
  const int panelW = std::min(layout.tankW - 28, 390);
  const int panelH = 268;
  const int px = layout.tankX + (layout.tankW - panelW) / 2;
  const int py = layout.waterTop + (layout.sandTop - layout.waterTop - panelH) / 2;

  renderer.fillRoundedRect(px, py, panelW, panelH, 12, Color::White);
  renderer.drawRoundedRect(px, py, panelW, panelH, 2, 12, true);

  const char* title = "Tank Info";
  const int titleW = renderer.getTextWidth(UI_12_FONT_ID, title, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, px + (panelW - titleW) / 2, py + 12, title, true, EpdFontFamily::BOLD);
  renderer.fillRect(px + 16, py + 42, panelW - 32, 1, true);

  const uint8_t rank = fishpet::rankForCare(pet_.carePoints);
  const fishpet::Roster roster = fishpet::buildRoster(pet_);
  int bonusCount = 0;
  for (uint8_t s = 0; s < fishpet::SpeciesCount; ++s) {
    if (fishpet::hasBonusTankmate(pet_, s)) ++bonusCount;
  }

  char line[96];
  int ly = py + 52;
  std::snprintf(line, sizeof(line), "Fish: %s (%s)", fishpet::speciesName(pet_.species),
                fishpet::growthName(pet_.growth));
  renderer.drawText(UI_10_FONT_ID, px + 18, ly, line, true, EpdFontFamily::BOLD);
  ly += 25;

  std::snprintf(line, sizeof(line), "Rank: %u/%u  |  XP: %lu  |  Eggs: %u", unsigned(rank),
                unsigned(fishpet::kMaxTankRank), static_cast<unsigned long>(pet_.carePoints),
                unsigned(pet_.eggCount));
  renderer.drawText(UI_10_FONT_ID, px + 18, ly, line, true);
  ly += 25;

  std::snprintf(line, sizeof(line), "Groups: %u  |  Bonus: %d/6  |  Special: %u", unsigned(roster.count), bonusCount,
                unsigned(pet_.specialEggCount));
  renderer.drawText(UI_10_FONT_ID, px + 18, ly, line, true);
  ly += 25;

  std::snprintf(line, sizeof(line), "Preset: %s", fishpet::aquascapePresetName(fishpet::aquascapePreset(pet_)));
  renderer.drawText(UI_10_FONT_ID, px + 18, ly, line, true);
  ly += 25;

  std::snprintf(line, sizeof(line), "Substrate: %s (%u/%u)",
                fishpet::substrateName(fishpet::substrateStyle(pet_)),
                unsigned(fishpet::substrateUnlockCount(pet_)), unsigned(fishpet::SubstrateCount));
  renderer.drawText(UI_10_FONT_ID, px + 18, ly, line, true);
  ly += 25;

  char age[24];
  formatAge(pet_.ageMinutes, age, sizeof(age));
  std::snprintf(line, sizeof(line), "Age: %s  |  Sleep: %s", age, fishpet::sleepModeLabel(pet_.sleepMode));
  renderer.drawText(UI_10_FONT_ID, px + 18, ly, line, true);
  ly += 26;

  // Rotating lightweight daily reading nudge.
  static const char* const kDailyGoals[3] = {
      "Goal: Read 20m today for +2 Care",
      "Goal: Turn 30 pages for a happy tank",
      "Goal: Finish a chapter to grow XP",
  };
  const char* goal = kDailyGoals[(statsSnap_.completedBooks + statsSnap_.longestReadingStreak) % 3];
  const int gw = renderer.getTextWidth(UI_10_FONT_ID, goal, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, px + (panelW - gw) / 2, ly, goal, true, EpdFontFamily::BOLD);

  const char* dismiss = "Press any key to close";
  const int disW = renderer.getTextWidth(UI_10_FONT_ID, dismiss, EpdFontFamily::REGULAR);
  renderer.drawText(UI_10_FONT_ID, px + (panelW - disW) / 2, py + panelH - 28, dismiss, true);
}

void FishPetActivity::openSpecialBlindBox() {
  if (pet_.specialEggCount == 0) {
    statusMsg_ = "No Special Eggs yet - unlock badges!";
    statusUntil_ = millis() + kStatusMs;
    requestUpdate();
    return;
  }
  uint32_t seed = 0;
#ifndef SIMULATOR
  seed = esp_random();
#else
  std::random_device rd;
  seed = rd();
#endif
  bool unlockedSubstrate = false;
  const uint8_t picked = fishpet::openSpecialEgg(pet_, seed, &unlockedSubstrate);
  if (picked == fishpet::RareUnset) {
    celebrateFrames_ = 4;
    if (unlockedSubstrate) {
      char msg[64];
      std::snprintf(msg, sizeof(msg), "Substrate: %s! +10 Care",
                    fishpet::substrateName(fishpet::substrateStyle(pet_)));
      statusMsg_ = msg;
    } else {
      statusMsg_ = "All rares collected! +10 Care";
    }
    statusUntil_ = millis() + kMilestoneStatusMs;
    ignoreInputUntil_ = millis() + 250UL;
    dirty_ = true;
    saveStateNow();
    requestUpdate();
    return;
  }
  rareRevealItem_ = picked;
  rareRevealFrames_ = 6;
  celebrateFrames_ = 4;
  statusMsg_.clear();
  statusUntil_ = 0;
  ignoreInputUntil_ = millis() + 250UL;
  const fishpet::AquariumLayout layout =
      fishpet::computeAquariumLayout(renderer.getScreenWidth(), renderer.getScreenHeight(), false);
  initRareActors(layout);
  dirty_ = true;
  saveStateNow();
  requestUpdate();
}

void FishPetActivity::drawRareReveal(const fishpet::AquariumLayout& layout) const {
  if (rareRevealItem_ >= fishpet::kRareCount) return;
  const int panelW = std::min(layout.tankW - 44, 320);
  const int panelH = 216;
  const int px = layout.tankX + (layout.tankW - panelW) / 2;
  const int py = layout.waterTop + (layout.sandTop - layout.waterTop - panelH) / 2;

  renderer.fillRoundedRect(px, py, panelW, panelH, 12, Color::White);
  renderer.drawRoundedRect(px, py, panelW, panelH, 3, 12, true);
  renderer.drawRoundedRect(px + 5, py + 5, panelW - 10, panelH - 10, 1, 9, true);

  const char* title = "RARE BLIND BOX!";
  const int titleW = renderer.getTextWidth(UI_12_FONT_ID, title, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, px + (panelW - titleW) / 2, py + 14, title, true, EpdFontFamily::BOLD);

  const auto& sp = fishart::rareSprite(rareRevealItem_);
  int scale = 2;
  while (scale > 1 && (sp.width * scale > panelW - 44 || sp.height * scale > 104)) --scale;
  const int sx = px + (panelW - sp.width * scale) / 2;
  const int sy = py + 46 + (104 - sp.height * scale) / 2;
  fishart::drawOutlinedPackedSprite(renderer, sp, sx, sy, scale, false);

  const char* name = fishpet::rareItemName(rareRevealItem_);
  const int nameW = renderer.getTextWidth(UI_12_FONT_ID, name, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, px + (panelW - nameW) / 2, py + panelH - 58, name, true, EpdFontFamily::BOLD);

  const char* cat = fishpet::rareItemCategory(rareRevealItem_);
  const int catW = renderer.getTextWidth(UI_10_FONT_ID, cat, EpdFontFamily::REGULAR);
  renderer.drawText(UI_10_FONT_ID, px + (panelW - catW) / 2, py + panelH - 30, cat, true);
}

void FishPetActivity::drawBadgeUnlockPopup(const fishpet::AquariumLayout& layout) const {
  if (badgePopupMask_ == 0) return;
  const int panelW = std::min(layout.tankW - 32, 356);
  const int panelH = 152;
  const int px = layout.tankX + (layout.tankW - panelW) / 2;
  const int py = layout.waterTop + (layout.sandTop - layout.waterTop - panelH) / 2;

  renderer.fillRoundedRect(px, py, panelW, panelH, 12, Color::White);
  renderer.drawRoundedRect(px, py, panelW, panelH, 3, 12, true);
  renderer.drawRoundedRect(px + 5, py + 5, panelW - 10, panelH - 10, 1, 9, true);

  const char* title = "BADGE UNLOCKED!";
  const int tw = renderer.getTextWidth(UI_12_FONT_ID, title, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, px + (panelW - tw) / 2, py + 16, title, true, EpdFontFamily::BOLD);

  uint8_t first = 0;
  uint8_t count = 0;
  for (uint8_t i = 0; i < fishpet::kBadgeCount; ++i) {
    if ((badgePopupMask_ & (1u << i)) != 0) {
      if (count == 0) first = i;
      ++count;
    }
  }
  char line[64];
  if (count == 1) {
    std::snprintf(line, sizeof(line), "%s (%s)", fishpet::badgeName(first), fishpet::badgeRequirement(first));
  } else {
    std::snprintf(line, sizeof(line), "%s +%u more!", fishpet::badgeName(first), unsigned(count - 1));
  }
  const int lw = renderer.getTextWidth(UI_10_FONT_ID, line, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, px + (panelW - lw) / 2, py + 62, line, true, EpdFontFamily::BOLD);

  char sub[48];
  std::snprintf(sub, sizeof(sub), "+%u Special Blind-Box Egg%s", unsigned(count), count == 1 ? "" : "s");
  const int sw = renderer.getTextWidth(UI_10_FONT_ID, sub, EpdFontFamily::REGULAR);
  renderer.drawText(UI_10_FONT_ID, px + (panelW - sw) / 2, py + 92, sub, true);

  const char* hint = "Hold OK: Open Special Egg";
  const int hw = renderer.getTextWidth(UI_10_FONT_ID, hint, EpdFontFamily::REGULAR);
  renderer.drawText(UI_10_FONT_ID, px + (panelW - hw) / 2, py + 118, hint, true);
}

void FishPetActivity::drawBadgesOverlay(const fishpet::AquariumLayout& layout) const {
  if (showingRarePreview_ && fishpet::isRareUnlocked(pet_, badgeCursor_)) {
    const int panelW = std::min(layout.tankW - 36, 350);
    const int panelH = 224;
    const int px = layout.tankX + (layout.tankW - panelW) / 2;
    const int py = layout.waterTop + (layout.sandTop - layout.waterTop - panelH) / 2;
    renderer.fillRoundedRect(px, py, panelW, panelH, 12, Color::White);
    renderer.drawRoundedRect(px, py, panelW, panelH, 3, 12, true);
    renderer.drawRoundedRect(px + 5, py + 5, panelW - 10, panelH - 10, 1, 9, true);

    const char* name = fishpet::rareItemName(badgeCursor_);
    const int nw = renderer.getTextWidth(UI_12_FONT_ID, name, EpdFontFamily::BOLD);
    renderer.drawText(UI_12_FONT_ID, px + (panelW - nw) / 2, py + 14, name, true, EpdFontFamily::BOLD);

    const auto& sp = fishart::rareSprite(badgeCursor_);
    int scale = 2;
    while (scale > 1 && (sp.width * scale > panelW - 44 || sp.height * scale > 104)) --scale;
    const int sx = px + (panelW - sp.width * scale) / 2;
    const int sy = py + 46 + (104 - sp.height * scale) / 2;
    fishart::drawOutlinedPackedSprite(renderer, sp, sx, sy, scale, false);

    const char* vis = fishpet::isRareVisible(pet_, badgeCursor_) ? "Shown in tank" : "Hidden from tank";
    const int vw = renderer.getTextWidth(UI_10_FONT_ID, vis, EpdFontFamily::BOLD);
    renderer.drawText(UI_10_FONT_ID, px + (panelW - vw) / 2, py + panelH - 54, vis, true, EpdFontFamily::BOLD);

    const char* hint = "OK: Show/Hide | Back: List";
    const int hw = renderer.getTextWidth(UI_10_FONT_ID, hint, EpdFontFamily::REGULAR);
    renderer.drawText(UI_10_FONT_ID, px + (panelW - hw) / 2, py + panelH - 28, hint, true);
    return;
  }

  const int panelW = std::min(layout.tankW - 10, 444);
  const int panelH = std::min(layout.sandTop - layout.waterTop - 6, 376);
  const int px = layout.tankX + (layout.tankW - panelW) / 2;
  const int py = layout.waterTop + (layout.sandTop - layout.waterTop - panelH) / 2;

  renderer.fillRoundedRect(px, py, panelW, panelH, 10, Color::White);
  renderer.drawRoundedRect(px, py, panelW, panelH, 2, 10, true);

  char hdr[64];
  std::snprintf(hdr, sizeof(hdr), "Badges %u/%u | Rare %u/%u", unsigned(fishpet::unlockedBadgeCount(pet_)),
                unsigned(fishpet::kBadgeCount), unsigned(fishpet::unlockedRareCount(pet_)),
                unsigned(fishpet::kRareCount));
  const int hw = renderer.getTextWidth(UI_10_FONT_ID, hdr, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, px + (panelW - hw) / 2, py + 8, hdr, true, EpdFontFamily::BOLD);
  renderer.fillRect(px + 12, py + 32, panelW - 24, 1, true);

  int ly = py + 38;
  const int rowStep = std::max(18, (panelH - 76) / fishpet::kBadgeCount);
  for (uint8_t i = 0; i < fishpet::kBadgeCount; ++i) {
    const bool got = fishpet::isBadgeUnlocked(pet_, i);
    const bool gotRare = fishpet::isRareUnlocked(pet_, i);
    const bool vis = fishpet::isRareVisible(pet_, i);
    if (i == badgeCursor_) {
      renderer.drawRoundedRect(px + 6, ly - 1, panelW - 12, rowStep - 1, 1, 4, true);
    }
    char line[72];
    if (got) {
      std::snprintf(line, sizeof(line), "[x] %s", fishpet::badgeName(i));
    } else {
      uint32_t target = 1;
      const uint32_t cur = fishpet::badgeProgress(statsSnap_, i, &target);
      std::snprintf(line, sizeof(line), "[ ] %s (%lu/%lu)", fishpet::badgeName(i), static_cast<unsigned long>(cur),
                    static_cast<unsigned long>(target));
    }
    renderer.drawText(UI_10_FONT_ID, px + 12, ly, line, true, EpdFontFamily::REGULAR);
    char rbuf[36];
    if (gotRare) {
      std::snprintf(rbuf, sizeof(rbuf), "%s%s", fishpet::rareItemName(i), vis ? "" : " (off)");
    } else {
      std::snprintf(rbuf, sizeof(rbuf), "???");
    }
    const int rw = renderer.getTextWidth(UI_10_FONT_ID, rbuf, gotRare ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
    renderer.drawText(UI_10_FONT_ID, px + panelW - 12 - rw, ly, rbuf, true,
                      gotRare ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
    ly += rowStep;
  }

  const char* dismiss = "OK: Toggle | Right: Preview | Back: Close";
  const int dw = renderer.getTextWidth(UI_10_FONT_ID, dismiss, EpdFontFamily::REGULAR);
  renderer.drawText(UI_10_FONT_ID, px + (panelW - dw) / 2, py + panelH - 28, dismiss, true);
}

void FishPetActivity::initRareActors(const fishpet::AquariumLayout& layout) {
  const int fullMinY = layout.waterTop + 14;
  for (uint8_t r = 0; r < fishpet::kRareFishCount; ++r) {
    const auto& sp = fishart::rareSprite(r);
    const int minX = layout.tankX + 10;
    const int maxX = std::max(minX, layout.tankX + layout.tankW - 10 - sp.width);
    const int spanX = std::max(1, maxX - minX + 1);
    const int fullMaxY = std::max(fullMinY, layout.sandTop - sp.height - 4);
    rareActors_[r].x = minX + ((static_cast<int>(r) * 73 + 29) % spanX);
    if (r == fishpet::RareKuhliLoach || r == fishpet::RareHillstreamLoach || r == fishpet::RareGoby ||
        r == fishpet::RareAxolotl) {
      rareActors_[r].y = fullMaxY;
      rareActors_[r].vx = (r & 1) ? -5 : 5;
      rareActors_[r].vy = 0;
    } else if (r == fishpet::RareAngelfish) {
      rareActors_[r].y = fullMinY + (fullMaxY - fullMinY) * 28 / 100;
      rareActors_[r].vx = 4;
      rareActors_[r].vy = 1;
    } else if (r == fishpet::RareGlassCatfish) {
      rareActors_[r].y = fullMinY + (fullMaxY - fullMinY) * 44 / 100;
      rareActors_[r].vx = -3;
      rareActors_[r].vy = 1;
    } else {
      // Baby Turtle cruises mid-water and gently bobs toward the surface.
      rareActors_[r].y = fullMinY + (fullMaxY - fullMinY) * 36 / 100;
      rareActors_[r].vx = 4;
      rareActors_[r].vy = -2;
    }
  }
}

void FishPetActivity::updateRareActors(const fishpet::AquariumLayout& layout, bool awake) {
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
  const int fullMinY = layout.waterTop + 12;
  for (uint8_t r = 0; r < fishpet::kRareFishCount; ++r) {
    if (!fishpet::isRareVisible(pet_, r)) continue;
    const auto& sp = fishart::rareSprite(r);
    const int minX = layout.tankX + 10;
    const int maxX = std::max(minX, layout.tankX + layout.tankW - 10 - sp.width);
    const int fullMaxY = std::max(fullMinY, layout.sandTop - sp.height - 4);
    RareActor& a = rareActors_[r];
    if (r == fishpet::RareGoby) {
      // Cute goby hops between resting spots every other frame.
      if ((animFrame_ & 1) == 0) a.x += a.vx * 2;
      a.y = fullMaxY;
      bounce(a.x, a.vx, minX, maxX);
    } else if (r == fishpet::RareHillstreamLoach) {
      // Hillstream Loach clings to side glass walls for a beat, then glides across the bottom.
      if ((animFrame_ % 8) < 2 && (a.x <= minX + 4 || a.x >= maxX - 4)) {
        a.y = std::max(fullMinY + 24, a.y - 4);
      } else {
        a.x += a.vx;
        a.y = fullMaxY;
        bounce(a.x, a.vx, minX, maxX);
      }
    } else if (r == fishpet::RareKuhliLoach || r == fishpet::RareAxolotl) {
      a.x += a.vx;
      a.y = fullMaxY;
      bounce(a.x, a.vx, minX, maxX);
    } else if (r == fishpet::RareTurtle) {
      // Baby Turtle cruises upper-mid water and surfaces periodically for air.
      a.x += a.vx;
      a.y += a.vy;
      bounce(a.x, a.vx, minX, maxX);
      bounce(a.y, a.vy, fullMinY, fullMinY + (fullMaxY - fullMinY) * 42 / 100);
    } else if (r == fishpet::RareAngelfish) {
      a.x += a.vx;
      a.y += a.vy;
      bounce(a.x, a.vx, minX, maxX);
      bounce(a.y, a.vy, fullMinY + (fullMaxY - fullMinY) * 16 / 100, fullMinY + (fullMaxY - fullMinY) * 52 / 100);
    } else {
      a.x += a.vx;
      a.y += a.vy;
      bounce(a.x, a.vx, minX, maxX);
      bounce(a.y, a.vy, fullMinY + (fullMaxY - fullMinY) * 34 / 100, fullMinY + (fullMaxY - fullMinY) * 66 / 100);
    }
  }
}

void FishPetActivity::openTankMenu() {
  static char sSpecialLabel[36];
  static char sBadgesLabel[36];
  static char sPresetLabel[40];
  static char sSubstrateLabel[44];
  std::snprintf(sSpecialLabel, sizeof(sSpecialLabel), "Open Special Egg (%u)", unsigned(pet_.specialEggCount));
  std::snprintf(sBadgesLabel, sizeof(sBadgesLabel), "Badges & Rare (%u/%u)",
                unsigned(fishpet::unlockedRareCount(pet_)), unsigned(fishpet::kRareCount));
  std::snprintf(sPresetLabel, sizeof(sPresetLabel), "Preset: %s",
                fishpet::aquascapePresetName(fishpet::aquascapePreset(pet_)));
  std::snprintf(sSubstrateLabel, sizeof(sSubstrateLabel), "Substrate: %s",
                fishpet::substrateName(fishpet::substrateStyle(pet_)));
  static const char* kOptions[9] = {
      "Egg cadence: every 3 books",
      "Egg cadence: every 5 books",
      "Egg cadence: every 10 books",
      "Refresh screen (de-ghost)",
      "Tank info",
      sSpecialLabel,
      sBadgesLabel,
      sPresetLabel,
      sSubstrateLabel,
  };
  tankMenu_.setCancelCallback([this] { lastInputAt_ = millis(); });
  tankMenu_.show("Tank Menu", kOptions, 9, fishpet::eggCadenceIndex(pet_), [this](int idx) {
    if (idx == 3) {
      manualFullRefresh_ = true;
      statusMsg_ = "Screen refreshed";
      statusUntil_ = millis() + kStatusMs;
      lastInputAt_ = lastStepAt_ = millis();
      return;
    }
    if (idx == 4) {
      showingTankInfo_ = true;
      lastInputAt_ = lastStepAt_ = millis();
      return;
    }
    if (idx == 5) {
      openSpecialBlindBox();
      lastInputAt_ = lastStepAt_ = millis();
      return;
    }
    if (idx == 6) {
      showingBadges_ = true;
      showingRarePreview_ = false;
      lastInputAt_ = lastStepAt_ = millis();
      return;
    }
    if (idx == 7) {
      const uint8_t p = fishpet::cycleAquascapePreset(pet_);
      char msg[48];
      std::snprintf(msg, sizeof(msg), "Preset: %s", fishpet::aquascapePresetName(p));
      statusMsg_ = msg;
      statusUntil_ = millis() + kStatusMs;
      dirty_ = true;
      saveStateNow();
      lastInputAt_ = lastStepAt_ = millis();
      return;
    }
    if (idx == 8) {
      const uint8_t s = fishpet::cycleSubstrateStyle(pet_);
      char msg[48];
      std::snprintf(msg, sizeof(msg), "Substrate: %s", fishpet::substrateName(s));
      statusMsg_ = msg;
      statusUntil_ = millis() + kStatusMs;
      dirty_ = true;
      saveStateNow();
      lastInputAt_ = lastStepAt_ = millis();
      return;
    }
    fishpet::setEggCadence(pet_, static_cast<uint8_t>(idx));
    uint32_t completedBooks = 0;
    const uint8_t newEggs = fishpet::collectReadingEggs(pet_, &completedBooks);
    refreshEggStatus(completedBooks);
    dirty_ = true;
    saveStateNow();
    char msg[80];
    std::snprintf(msg, sizeof(msg), "Egg cadence: every %u books", unsigned(fishpet::eggCadenceBooks(pet_)));
    statusMsg_ = msg;
    if (newEggs > 0) {
      char suffix[24];
      std::snprintf(suffix, sizeof(suffix), " (+%u egg%s)", unsigned(newEggs), (newEggs == 1) ? "" : "s");
      statusMsg_ += suffix;
    }
    statusUntil_ = millis() + kStatusMs;
    lastInputAt_ = lastStepAt_ = millis();
  });
  paused_ = false;
  statusMsg_.clear();
  statusUntil_ = 0;
  lastInputAt_ = lastStepAt_ = millis();
  requestUpdate();
}

void FishPetActivity::refreshEggStatus(uint32_t completedBooks) {
  eggCadenceBooks_ = fishpet::eggCadenceBooks(pet_);
  if (pet_.eggCount >= fishpet::kMaxPendingMysteryEggs) {
    eggsFull_ = true;
    eggProgressBooks_ = 0;
    return;
  }
  eggsFull_ = false;
  uint32_t since = (completedBooks > pet_.lastBooksCount) ? completedBooks - pet_.lastBooksCount : 0;
  if (since > eggCadenceBooks_) since = eggCadenceBooks_;
  eggProgressBooks_ = static_cast<uint8_t>(since);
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
  initRareActors(layout);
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
      // its creation time; on the sand it crawls horizontally as a pair and
      // gently forages toward waste spots when present.
      const uint32_t elapsed = static_cast<uint32_t>(nowMs - group.bornMs);
      const uint8_t depth = fishpet::coryDepthPercent(elapsed);
      group.y = fullMinY + ((fullMaxY - fullMinY) * static_cast<int>(depth) + 50) / 100;
      if (pet_.waste > 0 && depth >= 90) {
        const int targetX = layout.tankX + 135;
        const int dx = targetX - (group.x + sw / 2);
        if (std::abs(dx) > 12) group.vx = (dx > 0) ? std::abs(group.vx) : -std::abs(group.vx);
      }
      group.x += group.vx;
      bounce(group.x, group.vx, minX, maxX);
    } else if (group.species == fishpet::Pufferfish && pufferPuffFrames_ > 0) {
      // Hover in place while bloated before resuming normal swim.
      group.y = clampInt(group.y, fullMinY, fullMaxY);
    } else if (foodX_ >= 0 && foodY_ >= 0 && group.species != fishpet::Pufferfish) {
      // Feeding frenzy: community fish dart toward falling flakes.
      const int dx = foodX_ - (group.x + sw / 2);
      const int dy = foodY_ - (group.y + sh / 2);
      const int speed = std::max(3, std::min(7, static_cast<int>(profile.speed)));
      if (std::abs(dx) > 6) {
        const int stepX = (dx > 0) ? speed : -speed;
        group.x += stepX;
        group.vx = stepX;
      }
      if (std::abs(dy) > 6) {
        const int stepY = (dy > 0) ? std::max(2, speed / 2) : -std::max(2, speed / 2);
        group.y += stepY;
      }
      bounce(group.x, group.vx, minX, maxX);
    } else {
      const int bandMinY = fullMinY + ((fullMaxY - fullMinY) * profile.minDepthPct + 50) / 100;
      const int bandMaxY = fullMinY + ((fullMaxY - fullMinY) * profile.maxDepthPct + 50) / 100;
      if (group.species == fishpet::Catfish && pet_.waste > 0) {
        const int targetX = layout.tankX + 135;
        const int dx = targetX - (group.x + sw / 2);
        if (std::abs(dx) > 16) group.vx = (dx > 0) ? std::abs(group.vx) : -std::abs(group.vx);
      }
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
  updateRareActors(layout, !sleeping_);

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
      if (pet_.specialEggCount > 0) {
        // Tiny corner dot signals unopened Special Blind-Box Egg(s).
        renderer.fillRoundedRect(sx + 4, toolY + 4, 7, 7, 3, fg ? Color::Black : Color::White);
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

  renderer.drawText(UI_12_FONT_ID, 20, 32, "Choose Your Fish", true, EpdFontFamily::BOLD);
  char subtitle[96];
  fitTextToBuffer(renderer, UI_10_FONT_ID, "Same species for life: Egg to Elder.", W - 40, EpdFontFamily::REGULAR,
                  subtitle, sizeof(subtitle));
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
  renderer.drawText(UI_12_FONT_ID, 20, 26, "Virtual Aquarium", true, EpdFontFamily::BOLD);
  char header[48];
  std::snprintf(header, sizeof(header), "%s | %s", fishpet::speciesName(pet_.species),
                fishpet::growthName(pet_.growth));
  char fittedHeader[48];
  fitTextToBuffer(renderer, UI_10_FONT_ID, header, W - 200, EpdFontFamily::BOLD, fittedHeader, sizeof(fittedHeader));
  const int headerW = renderer.getTextWidth(UI_10_FONT_ID, fittedHeader, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, W - 20 - headerW, 30, fittedHeader, true, EpdFontFamily::BOLD);
  fishpet::drawGrowthPips(renderer, 20, 58, pet_.growth);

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
    if (foodY_ < layout.waterTop + 36) {
      // Water-surface ripple where flakes hit the tank top.
      const int rw = 18 + (foodY_ - layout.waterTop);
      renderer.drawLine(foodX_ - rw, layout.waterTop + 2, foodX_ + rw, layout.waterTop + 2, 1, true);
      renderer.drawLine(foodX_ - rw / 2, layout.waterTop + 5, foodX_ + rw / 2, layout.waterTop + 5, 1, true);
    }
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

  for (uint8_t r = 0; r < fishpet::kRareFishCount; ++r) {
    if (!fishpet::isRareVisible(pet_, r)) continue;
    const auto& sp = fishart::rareSprite(r);
    const RareActor& a = rareActors_[r];
    const int bob = (r == fishpet::RareGoby && (animFrame_ & 1)) ? -4 : ((animFrame_ + r) & 1 ? -1 : 1);
    fishart::drawOutlinedPackedSprite(renderer, sp, a.x, a.y + bob, 1, a.vx < 0);
    // Baby Turtle releases a tiny air bubble when breathing near the surface.
    if (r == fishpet::RareTurtle && a.y < layout.waterTop + 34) {
      const int bx = a.x + (a.vx < 0 ? 4 : sp.width - 4);
      const int by = std::max(layout.waterTop + 6, a.y - 6 - ((animFrame_ & 1) ? 4 : 0));
      renderer.fillRoundedRect(bx, by, 5, 5, 2, Color::Black);
      renderer.fillRoundedRect(bx + 1, by + 1, 3, 3, 1, Color::White);
    }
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
  renderer.drawText(UI_10_FONT_ID, 24, layout.infoY + 2, fittedInfo1, true);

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
  renderer.drawText(UI_10_FONT_ID, 24, layout.infoY + 24, fittedInfo2, true);

  char eggInfo[80];
  if (pet_.specialEggCount > 0) {
    std::snprintf(eggInfo, sizeof(eggInfo), "Special Egg x%u! Hold Confirm: Menu", unsigned(pet_.specialEggCount));
  } else if (eggsFull_) {
    std::snprintf(eggInfo, sizeof(eggInfo), "Eggs full | Hold Confirm: Menu");
  } else {
    std::snprintf(eggInfo, sizeof(eggInfo), "Next egg %u/%u | Hold Confirm: Menu", unsigned(eggProgressBooks_),
                  unsigned(eggCadenceBooks_));
  }
  char fittedEggInfo[80];
  fitTextToBuffer(renderer, UI_10_FONT_ID, eggInfo, W - 48, EpdFontFamily::REGULAR, fittedEggInfo,
                  sizeof(fittedEggInfo));
  renderer.drawText(UI_10_FONT_ID, 24, layout.infoY + 46, fittedEggInfo, true);

  char eggHint[20];
  const char* toolHint = fishpet::toolName(toolIdx_);
  if (toolIdx_ == fishpet::Eggs) {
    std::snprintf(eggHint, sizeof(eggHint), "Eggs (%u)", unsigned(pet_.eggCount));
    toolHint = eggHint;
  }
  const auto labels = mappedInput.mapLabels("Exit", toolHint, "Prev", "Next");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  if (rareRevealFrames_ > 0 && rareRevealItem_ < fishpet::kRareCount) {
    drawRareReveal(layout);
  } else if (badgePopupFrames_ > 0 && badgePopupMask_ != 0) {
    drawBadgeUnlockPopup(layout);
  }
  if (showingBadges_) {
    drawBadgesOverlay(layout);
  }
  if (showingTankInfo_) {
    drawTankInfoOverlay(layout);
  }
  if (tankMenu_.processRender(renderer, mappedInput)) return;
  presentFrame();
}

void FishPetActivity::presentFrame() {
  if (manualFullRefresh_) {
    manualFullRefresh_ = false;
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
    return;
  }
  // The aquarium is a live animation: never interrupt it with a HALF/FULL
  // waveform. Partial FAST updates only, including entry, Clean and pause.
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void FishPetActivity::loop() {
  using B = MappedInputManager::Button;
  const unsigned long now = millis();

  if (now < ignoreInputUntil_) return;

  if (tankMenu_.handleInput(mappedInput, [this] { requestUpdate(); })) {
    lastInputAt_ = now;
    return;
  }
  if (showingBadges_) {
    if (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack)) {
      if (!showingRarePreview_) badgeCursor_ = (badgeCursor_ + fishpet::kBadgeCount - 1) % fishpet::kBadgeCount;
      lastInputAt_ = now;
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageForward)) {
      if (!showingRarePreview_) badgeCursor_ = (badgeCursor_ + 1) % fishpet::kBadgeCount;
      lastInputAt_ = now;
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Confirm)) {
      if (fishpet::isRareUnlocked(pet_, badgeCursor_)) {
        fishpet::toggleRareVisible(pet_, badgeCursor_);
        dirty_ = true;
        saveStateNow();
      }
      lastInputAt_ = now;
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Right)) {
      if (fishpet::isRareUnlocked(pet_, badgeCursor_)) showingRarePreview_ = !showingRarePreview_;
      lastInputAt_ = now;
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Back) || mappedInput.wasReleased(B::Left)) {
      if (showingRarePreview_) {
        showingRarePreview_ = false;
      } else {
        showingBadges_ = false;
        manualFullRefresh_ = true;
      }
      lastInputAt_ = now;
      ignoreInputUntil_ = now + 200UL;
      requestUpdate();
    }
    return;
  }
  if (showingTankInfo_) {
    if (mappedInput.wasReleased(B::Back) || mappedInput.wasReleased(B::Confirm) || mappedInput.wasReleased(B::Left) ||
        mappedInput.wasReleased(B::Right) || mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::Down) ||
        mappedInput.wasReleased(B::PageBack) || mappedInput.wasReleased(B::PageForward)) {
      showingTankInfo_ = false;
      manualFullRefresh_ = true;
      lastInputAt_ = now;
      ignoreInputUntil_ = now + 200UL;
      requestUpdate();
    }
    return;
  }
  if (!choosingSpecies_ && mappedInput.isPressed(B::Confirm) && mappedInput.getHeldTime() >= kTankMenuHoldMs) {
    if (!tankMenuHoldHandled_) {
      tankMenuHoldHandled_ = true;
      openTankMenu();
    }
    return;
  }
  if (!mappedInput.isPressed(B::Confirm)) tankMenuHoldHandled_ = false;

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
                            (filterFrames_ > 0) || (cleanFrames_ > 0) || (hatchFrames_ > 0) ||
                            (rareRevealFrames_ > 0) || (badgePopupFrames_ > 0);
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
    if (rareRevealFrames_ > 0) {
      --rareRevealFrames_;
      if (rareRevealFrames_ == 0) {
        rareRevealItem_ = fishpet::RareUnset;
        manualFullRefresh_ = true;
      }
    }
    if (badgePopupFrames_ > 0) {
      --badgePopupFrames_;
      if (badgePopupFrames_ == 0) {
        badgePopupMask_ = 0;
        manualFullRefresh_ = true;
      }
    }
    updateActors();
    requestUpdate();
  }
}
