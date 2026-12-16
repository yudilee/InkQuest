#include "FishPetActivity.h"

#include <HalDisplay.h>
#include <MappedInputManager.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "FishPetReward.h"
#include "FishPetScene.h"
#include "FishPetSprites.h"
#include "FishPetStageSprites.h"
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
constexpr int kMaxFastRefreshes = 20;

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
  fullCleanOnce_ = false;
  toolIdx_ = 0;
  lightOn_ = true;
  sleeping_ = false;
  animFrame_ = 0;
  fastRefreshes_ = 0;
  foodX_ = foodY_ = toyX_ = toyY_ = -1;
  heartFrames_ = 0;
  celebrateFrames_ = 0;
  filterFrames_ = 0;
  statusMsg_.clear();
  statusUntil_ = 0;

  loadState();
  choosingSpecies_ = !fishpet::hasSpecies(pet_);
  if (choosingSpecies_) speciesChoiceIdx_ = 0;

  const unsigned long now = millis();
  lastStepAt_ = lastInputAt_ = lastSyncAt_ = lastSaveAt_ = now;
  syncElapsed(true);
  if (!choosingSpecies_) {
    if (pet_.growth > pet_.seenGrowth || fishpet::rankForCare(pet_.carePoints) > pet_.seenRank) {
      announceIfMilestone(pet_.seenGrowth, pet_.seenRank);
    }
    sleeping_ = pet_.sleepMode != fishpet::SleepOff;
  } else {
    sleeping_ = false;
  }
  lightOn_ = !sleeping_;
  initActorsForLayout();
  fullCleanOnce_ = true;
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
  if (pet_.growth > beforeGrowth) {
    std::string msg = "Grew into ";
    msg += fishpet::growthName(pet_.growth);
    msg += "!";
    if (newRank > beforeRank) {
      const char* mate = fishpet::tankmateNameForRank(newRank);
      if (mate && mate[0]) {
        msg += " ";
        msg += mate;
        msg += " joined!";
      }
    }
    statusMsg_ = msg;
  } else if (newRank > beforeRank) {
    const char* mate = fishpet::tankmateNameForRank(newRank);
    if (mate && mate[0]) {
      statusMsg_ = "Rank ";
      statusMsg_ += static_cast<char>('0' + newRank);
      statusMsg_ += "! ";
      statusMsg_ += mate;
      statusMsg_ += " joined!";
    } else {
      statusMsg_ = "Tank Rank up!";
    }
  } else {
    return false;
  }
  statusUntil_ = millis() + kMilestoneStatusMs;
  celebrateFrames_ = 4;
  fullCleanOnce_ = false;
  milestoneSave_ = true;
  pet_.seenGrowth = pet_.growth;
  pet_.seenRank = newRank;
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
  initActorsForLayout();
  statusMsg_ = std::string(fishpet::speciesName(pet_.species)) + " is ready!";
  statusUntil_ = millis() + kStatusMs;
  fastRefreshes_ = 0;
  fullCleanOnce_ = true;
  saveStateNow();
  requestUpdate(true);
}

void FishPetActivity::initActorsForLayout() {
  const fishpet::AquariumLayout layout =
      fishpet::computeAquariumLayout(renderer.getScreenWidth(), renderer.getScreenHeight(), false);
  const int dw = fishart::stageDisplayWidth(pet_.growth);
  const int widthSpan = layout.tankW;
  const int heightSpan = layout.sandTop - layout.waterTop;

  fishX_ = layout.tankX + widthSpan / 2 - dw / 2;
  fishY_ = layout.waterTop + heightSpan * 42 / 100;
  fishVx_ = 10;
  fishVy_ = 4;

  fish2X_ = layout.tankX + widthSpan * 62 / 100;
  fish2Y_ = layout.waterTop + heightSpan * 28 / 100;
  fish2Vx_ = -8;
  fish2Vy_ = 3;

  fish3X_ = layout.tankX + widthSpan * 42 / 100;
  fish3Y_ = layout.waterTop + heightSpan * 58 / 100;
  fish3Vx_ = 7;
  fish3Vy_ = -3;

  fish4X_ = layout.tankX + widthSpan * 24 / 100;
  fish4Y_ = layout.waterTop + heightSpan * 44 / 100;
  fish4Vx_ = 6;
  fish4Vy_ = 2;

  fish5X_ = layout.tankX + widthSpan * 34 / 100;
  fish5Vx_ = -5;

  shrimpX_ = layout.tankX + 70;
  snailX_ = layout.tankX + 180;
  bubbleY_ = layout.sandTop - 30;
  clampActorsToLayout();
}

void FishPetActivity::clampActorsToLayout() {
  const fishpet::AquariumLayout layout =
      fishpet::computeAquariumLayout(renderer.getScreenWidth(), renderer.getScreenHeight(), false);
  const int dw = fishart::stageDisplayWidth(pet_.growth);
  const int dh = fishart::stageDisplayHeight(pet_.growth);
  const int minX = layout.tankX + 8;
  const int maxX = std::max(minX, layout.tankX + layout.tankW - 8 - dw);
  const int minY = layout.waterTop + 8;
  const int maxY = std::max(minY, layout.sandTop - dh - 4);

  auto clampPos = [&](int& x, int& y) {
    x = clampInt(x, minX, maxX);
    y = clampInt(y, minY, maxY);
  };
  clampPos(fishX_, fishY_);
  clampPos(fish2X_, fish2Y_);
  clampPos(fish3X_, fish3Y_);
  clampPos(fish4X_, fish4Y_);
  fish5X_ = clampInt(fish5X_, minX, maxX);

  const int crewMin = layout.tankX + 32;
  const int crewMax = layout.tankX + layout.tankW - 60;
  shrimpX_ = clampInt(shrimpX_, crewMin, std::max(crewMin, crewMax));
  snailX_ = clampInt(snailX_, crewMin, std::max(crewMin, crewMax));
  bubbleY_ = clampInt(bubbleY_, layout.waterTop + 12, std::max(layout.waterTop + 12, layout.sandTop - 20));
}

void FishPetActivity::updateActors() {
  const fishpet::AquariumLayout layout =
      fishpet::computeAquariumLayout(renderer.getScreenWidth(), renderer.getScreenHeight(), false);
  const int dw = fishart::stageDisplayWidth(pet_.growth);
  const int dh = fishart::stageDisplayHeight(pet_.growth);
  const int minX = layout.tankX + 8;
  const int maxX = std::max(minX, layout.tankX + layout.tankW - 8 - dw);
  const int minY = layout.waterTop + 8;
  const int maxY = std::max(minY, layout.sandTop - dh - 4);
  const uint8_t rank = fishpet::rankForCare(pet_.carePoints);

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
      }
      bounce(fishX_, fishVx_, minX, maxX);
      bounce(fishY_, fishVy_, minY, maxY);
    }
  }

  if (!sleeping_) {
    auto moveMate = [&](int& x, int& y, int& vx, int& vy) {
      x += vx;
      y += vy;
      bounce(x, vx, minX, maxX);
      bounce(y, vy, minY, maxY);
    };
    if (rank >= 2) moveMate(fish2X_, fish2Y_, fish2Vx_, fish2Vy_);
    if (rank >= 3) moveMate(fish3X_, fish3Y_, fish3Vx_, fish3Vy_);
    if (rank >= 4) moveMate(fish4X_, fish4Y_, fish4Vx_, fish4Vy_);
    if (rank >= 5) {
      fish5X_ += fish5Vx_;
      bounce(fish5X_, fish5Vx_, minX, maxX);
    }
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
  const int dw = fishart::stageDisplayWidth(pet_.growth);
  const int dh = fishart::stageDisplayHeight(pet_.growth);

  const uint8_t beforeGrowth = pet_.growth;
  const uint8_t beforeRank = fishpet::rankForCare(pet_.carePoints);
  const fishpet::ToolResult result = fishpet::applyTool(pet_, idx, currentEpoch());

  if (idx == fishpet::Clean) fullCleanOnce_ = true;

  if (result.effective) {
    dirty_ = true;
    if (idx == fishpet::Filter) filterFrames_ = 4;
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
  const int slotW = innerW / 7;
  renderer.fillRect(innerX, toolY + toolH, innerW, 2, true);
  for (int i = 0; i < 7; ++i) {
    const int sx = innerX + i * slotW;
    const bool selected = (i == toolIdx_);
    if (selected) renderer.fillRect(sx + 2, toolY + 2, slotW - 4, toolH - 4, true);
    if (i > 0) renderer.fillRect(sx, toolY, 1, toolH, true);
    const int ix = sx + (slotW - 36) / 2;
    const int iy = toolY + (toolH - 30) / 2;
    const bool fg = !selected;
    switch (i) {
      case 0:
        fishart::drawSpriteRuns(renderer, fishart::kIconFeed, 12, ix, iy, 3, false, fg);
        break;
      case 1:
        fishart::drawSpriteRuns(renderer, fishart::kIconClean, 12, ix, iy, 3, false, fg);
        break;
      case 2:
        fishart::drawSpriteRuns(renderer, fishart::kIconFilter, 12, ix, iy, 3, false, fg);
        break;
      case 3:
        fishart::drawSpriteRuns(renderer, fishart::kIconMed, 12, ix, iy, 3, false, fg);
        break;
      case 4:
        fishart::drawSpriteRuns(renderer, fishart::kIconHeart, 12, ix, iy, 3, false, fg);
        break;
      case 5:
        fishart::drawSpriteRuns(renderer, fishart::kIconLight, 12, ix, iy, 3, false, fg);
        break;
      case 6:
        fishart::drawSpriteRuns(renderer, fishart::kIconSleep, 12, ix, iy, 3, false, fg);
        break;
      default:
        break;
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

    fishart::drawStageSprite(renderer, static_cast<uint8_t>(i), fishpet::Adult, 0, cardX + 34, y + (cardH - 54) / 2, 3,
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

  const int dw = fishart::stageDisplayWidth(pet_.growth);
  const int dh = fishart::stageDisplayHeight(pet_.growth);

  if (pet_.growth > fishpet::Egg) {
    const int bx = fishX_ + (fishVx_ > 0 ? dw - 8 : 2);
    drawBubble(bx, bubbleY_, 8);
    drawBubble(clampInt(bx + 6, layout.tankX + 8, layout.tankX + layout.tankW - 16),
               std::max(layout.waterTop + 10, bubbleY_ - 26), 6);
  }
  if (foodX_ >= 0 && foodY_ >= 0) {
    renderer.fillRect(foodX_ - 2, foodY_ - 2, 5, 5, true);
    renderer.fillRect(foodX_ + 8, foodY_ - 10, 4, 4, true);
  }
  if (toyX_ >= 0 && toyY_ >= 0) {
    renderer.fillRoundedRect(toyX_ - 7, toyY_ - 7, 14, 14, 7, Color::Black);
    renderer.fillRoundedRect(toyX_ - 4, toyY_ - 4, 8, 8, 4, Color::White);
  }
  if (filterFrames_ > 0) {
    const int range = std::max(40, layout.sandTop - layout.waterTop - 120);
    for (int i = 0; i < 3; ++i) {
      const int bx = clampInt(fishX_ + dw / 2 - 22 + i * 18 + ((animFrame_ * 7 + i * 11) % 13) - 6, layout.tankX + 8,
                              layout.tankX + layout.tankW - 20);
      const int by = layout.waterTop + 36 + ((animFrame_ * 17 + i * 29) % range);
      drawBubble(bx, by, 7 + ((i & 1) ? 2 : 0));
    }
  }

  // Main fish (egg rests on sand; fry and older stages swim in the same species).
  if (pet_.growth == fishpet::Egg) {
    const int ex = layout.tankX + layout.tankW / 2 - dw / 2;
    const int ey = layout.sandTop - dh + 4;
    fishpet::drawTankFish(renderer, pet_, pet_.species, ex, ey, 1, animFrame_);
  } else {
    fishpet::drawTankFish(renderer, pet_, pet_.species, fishX_, fishY_, fishVx_, animFrame_);
  }

  if (rank >= 2) fishpet::drawTankFish(renderer, pet_, fishpet::Guppy, fish2X_, fish2Y_, fish2Vx_, animFrame_);
  if (rank >= 3) fishpet::drawTankFish(renderer, pet_, fishpet::Molly, fish3X_, fish3Y_, fish3Vx_, animFrame_);
  if (rank >= 4) fishpet::drawTankFish(renderer, pet_, fishpet::Pufferfish, fish4X_, fish4Y_, fish4Vx_, animFrame_);
  if (rank >= 5) {
    fishpet::drawTankFish(renderer, pet_, fishpet::Catfish, fish5X_, layout.sandTop - dh - 2, fish5Vx_, animFrame_);
  }

  // Behavior indicators.
  if (sleeping_ && pet_.growth > fishpet::Egg) {
    renderer.drawText(UI_10_FONT_ID, fishX_ + dw + 2, fishY_ - 24, "Zzz", true, EpdFontFamily::BOLD);
  } else if (heartFrames_ > 0) {
    fishart::drawSpriteRuns(renderer, fishart::kIconHeart, 12, fishX_ + dw / 2 - 12, fishY_ - 24, 2, false, true);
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

  const char* mood = pet_.sick ? "SICK!" : (sleeping_ ? "SLEEP" : (pet_.happy >= 60 ? "HAPPY" : "BORED"));
  char footer[80];
  std::snprintf(footer, sizeof(footer), "[ %s ]  [ ALGAE: %u%% ]  [ RANK %u ]", mood, unsigned(pet_.algae),
                unsigned(rank));
  fishpet::drawTankFooter(renderer, layout, footer);

  const int colW = (W - 48 - 20) / 3;
  drawBar(24, layout.statsY, colW, "Hunger", pet_.hunger);
  drawBar(24 + colW + 10, layout.statsY, colW, "Happy", pet_.happy);
  drawBar(24 + 2 * (colW + 10), layout.statsY, colW, "Clean", static_cast<uint8_t>(100 - pet_.algae));

  char info1[96];
  const uint32_t nextXp = fishpet::nextGrowthXp(pet_.growth);
  if (nextXp > 0 && pet_.growth < fishpet::Elder) {
    std::snprintf(info1, sizeof(info1), "Rank %u | XP %lu/%lu | Next: %s", unsigned(rank),
                  static_cast<unsigned long>(pet_.carePoints), static_cast<unsigned long>(nextXp),
                  fishpet::growthName(static_cast<uint8_t>(pet_.growth + 1)));
  } else {
    std::snprintf(info1, sizeof(info1), "Rank %u | XP %lu | Max growth", unsigned(rank),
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

  const auto labels = mappedInput.mapLabels("Exit", fishpet::toolName(toolIdx_), "Prev", "Next");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  presentFrame();
}

void FishPetActivity::presentFrame() {
  const bool doHalf = fullCleanOnce_ || (fastRefreshes_ >= kMaxFastRefreshes);
  fullCleanOnce_ = false;
  if (doHalf) {
    fastRefreshes_ = 0;
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
  } else {
    ++fastRefreshes_;
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  }
}

void FishPetActivity::loop() {
  using B = MappedInputManager::Button;
  const unsigned long now = millis();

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

  const bool effectActive =
      (foodX_ >= 0) || (toyX_ >= 0) || (heartFrames_ > 0) || (celebrateFrames_ > 0) || (filterFrames_ > 0);
  if (!paused_ && (now - lastInputAt_ >= kPauseAfterMs) && !effectActive) {
    paused_ = true;
    fullCleanOnce_ = true;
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
    if (celebrateFrames_ > 0) {
      --celebrateFrames_;
      if (celebrateFrames_ == 0) fullCleanOnce_ = true;
    }
    updateActors();
    requestUpdate();
  }
}
