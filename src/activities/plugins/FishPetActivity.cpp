#include "FishPetActivity.h"

#include <HalDisplay.h>
#include <HalStorage.h>
#include <MappedInputManager.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "FishPetReward.h"
#include "FishPetSprites.h"
#include "components/UITheme.h"

namespace {
constexpr char kPetSavePath[] = "/.crosspoint/fishpet.dat";
constexpr uint8_t kMagic[4] = {'F', 'S', 'H', '2'};
constexpr int kTankX = 16;
constexpr int kTankY = 70;
constexpr int kTankW = 448;
constexpr int kTankH = 504;
constexpr int kToolH = 46;
constexpr int kFooterH = 34;
constexpr int kWaterTop = kTankY + kToolH + 14;
constexpr int kSandTop = kTankY + kTankH - kFooterH - 26;

const char* stageName(uint8_t stage) {
  switch (stage) {
    case 0:
      return "Egg";
    case 1:
      return "Baby Fry";
    case 2:
      return "Goldfish";
    case 3:
      return "Guppy";
    case 4:
      return "Betta Fish";
    case 5:
      return "Molly";
    default:
      return "Fish";
  }
}

const char* toolName(int idx) {
  static const char* kNames[7] = {"Feed", "Clean", "Filter", "Medicine", "Play", "Light", "Sleep"};
  return (idx >= 0 && idx < 7) ? kNames[idx] : "Tool";
}
}  // namespace

FishPetActivity::FishPetActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("FishPet", renderer, mappedInput) {}

void FishPetActivity::onEnter() {
  Activity::onEnter();
  prevOrientation_ = renderer.getOrientation();
  renderer.setOrientation(GfxRenderer::Portrait);
  loadState();
  applyElapsed();
  checkEvolution();
  lastStepAt_ = millis();
  lastInputAt_ = lastStepAt_;
  lastMinuteAt_ = lastStepAt_;
  paused_ = false;
  requestUpdate(true);
}

void FishPetActivity::onExit() {
  saveState();
  renderer.setOrientation(prevOrientation_);
  Activity::onExit();
}

void FishPetActivity::loadState() {
  HalFile f;
  if (!Storage.openFileForRead("FISH", kPetSavePath, f)) return;
  uint8_t buf[28];
  const int n = f.read(buf, sizeof(buf));
  f.close();
  if (n != sizeof(buf) || std::memcmp(buf, kMagic, 4) != 0) return;
  pet_.stage = std::min<uint8_t>(buf[4], 5);
  pet_.hunger = std::min<uint8_t>(buf[5], 100);
  pet_.algae = std::min<uint8_t>(buf[6], 100);
  pet_.happy = std::min<uint8_t>(buf[7], 100);
  pet_.sick = buf[8] ? 1 : 0;
  pet_.waste = std::min<uint8_t>(buf[9], 3);
  pet_.sleepScreen = std::min<uint8_t>(buf[10], 4);
  sleeping_ = (pet_.sleepScreen != 0);
  if (sleeping_) lightOn_ = false;
  std::memcpy(&pet_.ageMinutes, buf + 12, 4);
  std::memcpy(&pet_.carePoints, buf + 16, 4);
  std::memcpy(&pet_.lastSavedSec, buf + 20, 8);
}

void FishPetActivity::saveState() const {
  uint8_t buf[28];
  std::memset(buf, 0, sizeof(buf));
  std::memcpy(buf, kMagic, 4);
  buf[4] = pet_.stage;
  buf[5] = pet_.hunger;
  buf[6] = pet_.algae;
  buf[7] = pet_.happy;
  buf[8] = pet_.sick;
  buf[9] = pet_.waste;
  buf[10] = pet_.sleepScreen;
  std::memcpy(buf + 12, &pet_.ageMinutes, 4);
  std::memcpy(buf + 16, &pet_.carePoints, 4);
  const time_t now = std::time(nullptr);
  const uint64_t sec = (now > 1700000000) ? static_cast<uint64_t>(now) : pet_.lastSavedSec;
  std::memcpy(buf + 20, &sec, 8);

  HalFile f;
  if (Storage.openFileForWrite("FISH", kPetSavePath, f)) {
    f.write(buf, sizeof(buf));
    f.close();
  }
}

void FishPetActivity::applyElapsed() {
  const time_t now = std::time(nullptr);
  if (now <= 1700000000 || pet_.lastSavedSec == 0 || static_cast<uint64_t>(now) <= pet_.lastSavedSec) return;
  const uint64_t mins = (static_cast<uint64_t>(now) - pet_.lastSavedSec) / 60;
  if (mins == 0) return;
  const uint32_t addMins = static_cast<uint32_t>(std::min<uint64_t>(mins, 60 * 24 * 7));
  pet_.ageMinutes += addMins;
  const uint32_t decayH = std::min<uint32_t>(80, addMins / 20);
  // Shrimp & snail slow down algae buildup!
  const uint32_t addAlgae = std::min<uint32_t>(65, addMins / 45);
  pet_.hunger = (pet_.hunger > decayH) ? static_cast<uint8_t>(pet_.hunger - decayH) : 10;
  pet_.algae = static_cast<uint8_t>(std::min<uint32_t>(90, pet_.algae + addAlgae));
  pet_.happy = (pet_.happy > decayH) ? static_cast<uint8_t>(pet_.happy - decayH) : 15;
  if (pet_.algae >= 75 || pet_.hunger <= 15) pet_.sick = 1;
}

int FishPetActivity::level() const { return fishpet::levelForCare(pet_.carePoints); }

void FishPetActivity::checkEvolution() {
  if (pet_.stage == 0 && (pet_.carePoints >= 5 || pet_.ageMinutes >= 5)) {
    pet_.stage = 1;
    statusMsg_ = "Egg hatched!";
    statusUntil_ = millis() + 2500;
  } else if (pet_.stage == 1 && (pet_.carePoints >= 25 || pet_.ageMinutes >= 120)) {
    pet_.stage = 2;  // Goldfish
    statusMsg_ = "Grew into Goldfish!";
    statusUntil_ = millis() + 2500;
  } else if (pet_.stage == 2 && (pet_.carePoints >= 100 || pet_.ageMinutes >= 60 * 24)) {
    pet_.stage = (pet_.algae <= 20) ? 4 : 3;  // Betta or Guppy
    statusMsg_ = std::string("Evolved: ") + stageName(pet_.stage) + "!";
    statusUntil_ = millis() + 2500;
  }
}

void FishPetActivity::activateTool(int idx) {
  const unsigned long now = millis();
  switch (idx) {
    case 0:  // Feed
      if (sleeping_) {
        sleeping_ = false;
        lightOn_ = true;
      }
      if (pet_.hunger >= 90) {
        statusMsg_ = "Fish is full!";
      } else {
        pet_.hunger = static_cast<uint8_t>(std::min(100, int(pet_.hunger) + 25));
        pet_.happy = static_cast<uint8_t>(std::min(100, int(pet_.happy) + 5));
        pet_.carePoints += 2;
        if (pet_.waste < 3 && (animFrame_ % 3 == 0)) ++pet_.waste;
        foodX_ = std::max(kTankX + 50, std::min(kTankX + kTankW - 50, fishX_ + (fishVx_ > 0 ? 35 : -35)));
        foodY_ = kWaterTop + 6;
        statusMsg_ = "Feeding flakes!";
      }
      break;
    case 1:  // Clean waste & algae (+ manual ghosting cleanup!)
      if (pet_.waste == 0 && pet_.algae < 15) {
        fullCleanOnce_ = true;
        statusMsg_ = "Already spotless!";
      } else {
        pet_.waste = 0;
        pet_.algae = (pet_.algae > 35) ? static_cast<uint8_t>(pet_.algae - 35) : 0;
        pet_.carePoints += 2;
        fullCleanOnce_ = true;
        statusMsg_ = "Cleaned waste & algae!";
      }
      break;
    case 2:  // Filter / water change + cycle decor
      if (pet_.algae >= 15) {
        pet_.algae = (pet_.algae > 25) ? static_cast<uint8_t>(pet_.algae - 25) : 0;
        pet_.happy = static_cast<uint8_t>(std::min(100, int(pet_.happy) + 8));
        pet_.carePoints += 1;
      }
      decorIdx_ = (decorIdx_ + 1) % 3;
      statusMsg_ = "Water filtered!";
      break;
    case 3:  // Medicine
      if (pet_.sick) {
        pet_.sick = 0;
        pet_.happy = static_cast<uint8_t>(std::min(100, int(pet_.happy) + 20));
        pet_.carePoints += 3;
        statusMsg_ = "Fish feels better!";
      } else {
        statusMsg_ = "Fish is healthy!";
      }
      break;
    case 4:  // Play / Heart + Pearl toy chase
      if (sleeping_) {
        sleeping_ = false;
        lightOn_ = true;
      }
      if (pet_.happy < 95) {
        pet_.happy = static_cast<uint8_t>(std::min(100, int(pet_.happy) + 20));
        pet_.carePoints += 2;
      }
      if (pet_.hunger > 5) pet_.hunger -= 3;
      heartFrames_ = 4;
      toyX_ = (fishX_ < kTankX + kTankW / 2) ? (kTankX + kTankW - 96) : (kTankX + 96);
      toyY_ = kWaterTop + 90;
      statusMsg_ = "Playing with pearl!";
      break;
    case 5:  // Light toggle
      lightOn_ = !lightOn_;
      statusMsg_ = lightOn_ ? "Tank light ON" : "Tank light OFF";
      break;
    case 6:  // Sleep toggle + Live Sleep Screen interval (OFF -> Static -> 15m -> 30m -> 1h)
      pet_.sleepScreen = (pet_.sleepScreen + 1) % 5;
      sleeping_ = (pet_.sleepScreen != 0);
      lightOn_ = !sleeping_;
      switch (pet_.sleepScreen) {
        case 1: statusMsg_ = "Sleep Screen: Static (no timer)"; break;
        case 2: statusMsg_ = "Live Sleep Screen: 15m refresh"; break;
        case 3: statusMsg_ = "Live Sleep Screen: 30m refresh"; break;
        case 4: statusMsg_ = "Live Sleep Screen: 1h refresh"; break;
        default: statusMsg_ = "Awake (Sleep Screen OFF)"; break;
      }
      break;
  }
  statusUntil_ = now + 2000;
  checkEvolution();
  saveState();
  requestUpdate();
}

void FishPetActivity::loop() {
  using B = MappedInputManager::Button;
  const unsigned long now = millis();

  if (mappedInput.wasReleased(B::Back)) {
    finish();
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
      requestUpdate();
      return;
    }
  }
  if (mappedInput.wasReleased(B::Left) || mappedInput.wasReleased(B::Up) ||
      mappedInput.wasReleased(B::PageBack)) {
    toolIdx_ = (toolIdx_ + 6) % 7;
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(B::Right) || mappedInput.wasReleased(B::Down) ||
      mappedInput.wasReleased(B::PageForward)) {
    toolIdx_ = (toolIdx_ + 1) % 7;
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(B::Confirm)) {
    activateTool(toolIdx_);
    return;
  }

  if (!paused_ && (now - lastInputAt_ >= 45000UL)) {
    paused_ = true;
    statusMsg_ = "Eco Pause (press any key)";
    statusUntil_ = 0;
    requestUpdate();
    return;
  }
  if (paused_) return;

  if (!statusMsg_.empty() && statusUntil_ != 0 && now >= statusUntil_) {
    statusMsg_.clear();
    statusUntil_ = 0;
  }

  const bool activeAnim = (foodX_ >= 0) || (toyX_ >= 0) || (heartFrames_ > 0) || (now - lastInputAt_ < 12000UL);
  const unsigned long stepInterval = sleeping_ ? 5000UL : (activeAnim ? 750UL : 3000UL);
  if (now - lastStepAt_ >= stepInterval) {
    lastStepAt_ = now;
    ++animFrame_;
    if (heartFrames_ > 0) --heartFrames_;

    // Main fish swim (resting near sand if sleeping)
    if (pet_.stage > 0) {
      if (sleeping_) {
        if (fishY_ < kSandTop - 36) fishY_ += 6;
      } else {
        if (foodX_ >= 0) {
          fishVx_ = (foodX_ >= fishX_) ? 12 : -12;
          fishX_ += fishVx_;
          foodY_ += 10;
          if ((std::abs(fishX_ - foodX_) < 22 && std::abs(fishY_ - foodY_) < 24) || foodY_ > kSandTop - 8) {
            foodX_ = -1;
            foodY_ = -1;
          }
        } else if (toyX_ >= 0) {
          fishVx_ = (toyX_ >= fishX_) ? 12 : -12;
          fishVy_ = (toyY_ >= fishY_) ? 8 : -8;
          fishX_ += fishVx_;
          fishY_ += fishVy_;
          if (std::abs(fishX_ - toyX_) < 26 && std::abs(fishY_ - toyY_) < 26) {
            toyX_ = -1;
            toyY_ = -1;
            heartFrames_ = 4;
          }
        } else {
          fishX_ += fishVx_;
          fishY_ += fishVy_;
        }
        if (fishX_ < kTankX + 36) {
          fishX_ = kTankX + 36;
          fishVx_ = std::abs(fishVx_);
        } else if (fishX_ > kTankX + kTankW - 72) {
          fishX_ = kTankX + kTankW - 72;
          fishVx_ = -std::abs(fishVx_);
        }
        if (fishY_ < kWaterTop + 26) {
          fishY_ = kWaterTop + 26;
          fishVy_ = std::abs(fishVy_);
        } else if (fishY_ > kSandTop - 46) {
          fishY_ = kSandTop - 46;
          fishVy_ = -std::abs(fishVy_);
        }
      }
    }

    // Companion fish (Guppy) unlocked at Lvl 2+
    if (level() >= 2 && !sleeping_) {
      fish2X_ += fish2Vx_;
      fish2Y_ += fish2Vy_;
      if (fish2X_ < kTankX + 40) {
        fish2X_ = kTankX + 40;
        fish2Vx_ = std::abs(fish2Vx_);
      } else if (fish2X_ > kTankX + kTankW - 74) {
        fish2X_ = kTankX + kTankW - 74;
        fish2Vx_ = -std::abs(fish2Vx_);
      }
      if (fish2Y_ < kWaterTop + 22) {
        fish2Y_ = kWaterTop + 22;
        fish2Vy_ = std::abs(fish2Vy_);
      } else if (fish2Y_ > kSandTop - 60) {
        fish2Y_ = kSandTop - 60;
        fish2Vy_ = -std::abs(fish2Vy_);
      }
    }

    // Companion fish 2 (Molly) unlocked at Lvl 3+
    if (level() >= 3 && !sleeping_) {
      fish3X_ += fish3Vx_;
      fish3Y_ += fish3Vy_;
      if (fish3X_ < kTankX + 40) {
        fish3X_ = kTankX + 40;
        fish3Vx_ = std::abs(fish3Vx_);
      } else if (fish3X_ > kTankX + kTankW - 74) {
        fish3X_ = kTankX + kTankW - 74;
        fish3Vx_ = -std::abs(fish3Vx_);
      }
      if (fish3Y_ < kWaterTop + 30) {
        fish3Y_ = kWaterTop + 30;
        fish3Vy_ = std::abs(fish3Vy_);
      } else if (fish3Y_ > kSandTop - 52) {
        fish3Y_ = kSandTop - 52;
        fish3Vy_ = -std::abs(fish3Vy_);
      }
    }

    // Companion fish 3 (Pufferfish) unlocked at Lvl 4+
    if (level() >= 4 && !sleeping_) {
      fish4X_ += fish4Vx_;
      fish4Y_ += fish4Vy_;
      if (fish4X_ < kTankX + 44) { fish4X_ = kTankX + 44; fish4Vx_ = std::abs(fish4Vx_); }
      else if (fish4X_ > kTankX + kTankW - 78) { fish4X_ = kTankX + kTankW - 78; fish4Vx_ = -std::abs(fish4Vx_); }
      if (fish4Y_ < kWaterTop + 40) { fish4Y_ = kWaterTop + 40; fish4Vy_ = std::abs(fish4Vy_); }
      else if (fish4Y_ > kSandTop - 54) { fish4Y_ = kSandTop - 54; fish4Vy_ = -std::abs(fish4Vy_); }
    }

    // Companion fish 4 (Catfish bottom-dweller) unlocked at Lvl 5+
    if (level() >= 5 && !sleeping_) {
      fish5X_ += fish5Vx_;
      if (fish5X_ < kTankX + 60) { fish5X_ = kTankX + 60; fish5Vx_ = std::abs(fish5Vx_); }
      else if (fish5X_ > kTankX + kTankW - 140) { fish5X_ = kTankX + kTankW - 140; fish5Vx_ = -std::abs(fish5Vx_); }
    }

    // Algae crew patrol along sandy seabed
    shrimpX_ += shrimpVx_;
    if (shrimpX_ < kTankX + 54) {
      shrimpX_ = kTankX + 54;
      shrimpVx_ = std::abs(shrimpVx_);
    } else if (shrimpX_ > kTankX + 200) {
      shrimpX_ = kTankX + 200;
      shrimpVx_ = -std::abs(shrimpVx_);
    }

    if (animFrame_ % 2 == 0) {
      snailX_ += snailVx_;
      if (snailX_ < kTankX + 180) {
        snailX_ = kTankX + 180;
        snailVx_ = std::abs(snailVx_);
      } else if (snailX_ > kTankX + kTankW - 110) {
        snailX_ = kTankX + kTankW - 110;
        snailVx_ = -std::abs(snailVx_);
      }
    }

    bubbleY_ -= 20;
    if (bubbleY_ < kWaterTop + 12) bubbleY_ = kSandTop - 30;

    if (now - lastMinuteAt_ >= 60000UL) {
      lastMinuteAt_ += 60000UL;
      if (now - lastMinuteAt_ >= 60000UL) lastMinuteAt_ = now;
      pet_.ageMinutes += 1;
      if (pet_.hunger > 0) --pet_.hunger;
      if (pet_.waste > 0 && pet_.algae < 100) pet_.algae = static_cast<uint8_t>(std::min(100, pet_.algae + 2));
      if (pet_.happy > 0 && (pet_.ageMinutes % 2 == 0)) --pet_.happy;
      if ((pet_.ageMinutes % 5 == 0) && pet_.algae < 20 && pet_.hunger >= 50) ++pet_.carePoints;  // Clean streak
      if (pet_.algae >= 80 || pet_.hunger <= 10) pet_.sick = 1;
      checkEvolution();
    }
    requestUpdate();
  }
}

void FishPetActivity::drawMainFish(int cx, int cy, int dir, int frame) const {
  const bool flip = (dir < 0);
  if (pet_.stage == 0) {
    const int ex = kTankX + kTankW / 2 - 12;
    const int ey = kSandTop - 24 + ((frame & 1) ? -1 : 0);
    fishart::drawSprite(renderer, fishart::kEgg, 10, ex, ey, 2);
    return;
  }
  if (pet_.stage == 1) {
    fishart::drawOutlinedSprite(renderer, fishart::kFryOut, fishart::kFryFill, 12, cx, cy, 2, flip);
    return;
  }
  const int sc = (level() >= 3) ? 3 : 2;
  if (pet_.stage == 3) {
    const auto& out = (frame & 1) ? fishart::kGuppyOut1 : fishart::kGuppyOut0;
    fishart::drawOutlinedSprite(renderer, out, fishart::kGuppyFill, 16, cx, cy, sc, flip);
    return;
  }
  if (pet_.stage == 4) {
    fishart::drawOutlinedSprite(renderer, fishart::kBettaOut, fishart::kBettaFill, 16, cx, cy, sc, flip);
    return;
  }
  if (pet_.stage == 5) {
    fishart::drawOutlinedSprite(renderer, fishart::kMollyOut, fishart::kMollyFill, 16, cx, cy, sc, flip);
    return;
  }
  const auto& out = (frame & 1) ? fishart::kGoldfishOut1 : fishart::kGoldfishOut0;
  fishart::drawOutlinedSprite(renderer, out, fishart::kGoldfishFill, 16, cx, cy, sc, flip);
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

void FishPetActivity::render(RenderLock&&) {
  const int W = renderer.getScreenWidth();
  renderer.clearScreen(0xFF);

  GUI.drawDisplayStatusBar(renderer, UITheme::getHeaderRect(renderer, 0).y);
  renderer.drawText(UI_12_FONT_ID, 20, 30, "Virtual Aquarium", true, EpdFontFamily::BOLD);
  const char* st = stageName(pet_.stage);
  const int stW = renderer.getTextWidth(UI_10_FONT_ID, st, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, W - 20 - stW, 36, st, true, EpdFontFamily::BOLD);

  const int tankW = W - 32;  // Adapts cleanly to both X4 (480px) and X3 (528px)
  const int tankX = 16;
  const int innerX = tankX + 6;
  const int innerW = tankW - 12;

  // Retro double pixel-art bezel
  renderer.drawRect(tankX, kTankY, tankW, kTankH, 3, true);
  renderer.drawRect(tankX + 5, kTankY + 5, tankW - 10, kTankH - 10, 1, true);

  // 7-Icon Toolbar inside top bezel
  const int slotW = innerW / 7;
  const int toolY = kTankY + 6;
  renderer.fillRect(innerX, toolY + kToolH, innerW, 2, true);
  for (int i = 0; i < 7; ++i) {
    const int sx = innerX + i * slotW;
    const bool sel = (i == toolIdx_);
    if (sel) renderer.fillRect(sx + 2, toolY + 2, slotW - 4, kToolH - 4, true);
    if (i > 0) renderer.fillRect(sx, toolY, 1, kToolH, true);

    const int ix = sx + (slotW - 36) / 2;
    const int iy = toolY + (kToolH - 30) / 2;
    const uint32_t* ico = fishart::kIconFeed;
    switch (i) {
      case 0: ico = fishart::kIconFeed; break;
      case 1: ico = fishart::kIconClean; break;
      case 2: ico = fishart::kIconFilter; break;
      case 3: ico = fishart::kIconMed; break;
      case 4: ico = fishart::kIconHeart; break;
      case 5: ico = fishart::kIconLight; break;
      case 6: ico = fishart::kIconSleep; break;
    }
    for (int row = 0; row < 10; ++row) {
      for (int col = 0; col < 12; ++col) {
        if ((ico[row] >> (11 - col)) & 1u) {
          renderer.fillRect(ix + col * 3, iy + row * 3, 3, 3, !sel);
        }
      }
    }
  }

  // Night tint dots when tank light is OFF
  if (!lightOn_) {
    for (int ny = kWaterTop + 8; ny < kSandTop - 4; ny += 12) {
      for (int nx = tankX + 14 + ((ny & 4) ? 6 : 0); nx < tankX + tankW - 14; nx += 14) {
        renderer.drawPixel(nx, ny, true);
      }
    }
  }

  // Glass algae smudges when Algae > 50%
  if (pet_.algae > 50) {
    const int smudges = (int(pet_.algae) - 45) / 5;
    for (int i = 0; i < smudges; ++i) {
      const int ax = tankX + 20 + ((i * 89) % (tankW - 48));
      const int ay = kWaterTop + 20 + ((i * 53) % (kSandTop - kWaterTop - 50));
      renderer.drawLine(ax, ay, ax + 6, ay - 4, 1, true);
      renderer.drawPixel(ax + 3, ay + 2, true);
    }
  }

  // Water surface wave
  for (int x = tankX + 12; x < tankX + tankW - 20; x += 20) {
    const int wy = kWaterTop + (((x / 20 + animFrame_) & 1) ? 2 : 0);
    renderer.drawLine(x, wy, x + 10, wy + (((animFrame_ & 1) == 0) ? 2 : -2), 1, true);
    renderer.drawLine(x + 10, wy + (((animFrame_ & 1) == 0) ? 2 : -2), x + 18, wy, 1, true);
  }

  // Textured sandy seabed
  renderer.drawLine(tankX + 6, kSandTop, tankX + 140, kSandTop - 4, 2, true);
  renderer.drawLine(tankX + 140, kSandTop - 4, tankX + 290, kSandTop + 2, 2, true);
  renderer.drawLine(tankX + 290, kSandTop + 2, tankX + tankW - 6, kSandTop - 4, 2, true);
  for (int sy = kSandTop + 4; sy < kTankY + kTankH - kFooterH - 8; sy += 5) {
    for (int sx = tankX + 12 + ((sy & 1) ? 4 : 0); sx < tankX + tankW - 12; sx += 9) {
      renderer.fillRect(sx, sy, 2, 2, true);
    }
  }

  // Diverse Aquatic Plants: Vallisneria (tall ribbon blades), Rotala (bushy stems), Java Moss (cushions)
  const int sway = (animFrame_ & 1) ? 4 : -4;
  // 1. Vallisneria (left: 3 tall wavy ribbon blades)
  for (int b = 0; b < 3; ++b) {
    const int bx = tankX + 24 + b * 11;
    const int bh = 110 + (b % 2) * 35;
    int cx = bx, cy = kSandTop - 2;
    for (int seg = 0; seg < bh / 22; ++seg) {
      const int nx = bx + ((seg & 1) ? sway : -sway / 2);
      const int ny = cy - 22;
      renderer.drawLine(cx, cy, nx, ny, 2, true);
      cx = nx;
      cy = ny;
    }
  }
  // 2. Rotala (fine opposite-leaf stems)
  auto drawRotala = [&](int px, int segs) {
    int cx = px, cy = kSandTop - 2;
    for (int s = 0; s < segs; ++s) {
      const int nx = px + ((s & 1) ? (sway / 2) : -(sway / 2));
      const int ny = cy - 14;
      renderer.drawLine(cx, cy, nx, ny, 2, true);
      renderer.fillRoundedRect(nx - 9, ny + 3, 8, 4, 2, Color::Black);
      renderer.fillRoundedRect(nx + 2, ny + 3, 8, 4, 2, Color::Black);
      cx = nx;
      cy = ny;
    }
  };
  drawRotala(tankX + 76, 6);
  drawRotala(tankX + tankW - 104, 5);
  // 3. Java Moss cushions on rocks/castle base
  auto drawMoss = [&](int mx, int my, int mw) {
    renderer.fillRoundedRect(mx, my, mw, 10, 5, Color::Black);
    for (int sx = mx + 3; sx < mx + mw - 3; sx += 5) {
      renderer.drawPixel(sx, my + 3, false);
      renderer.drawPixel(sx + 2, my + 6, false);
    }
  };
  drawMoss(tankX + 102, kSandTop - 8, 32);
  drawMoss(tankX + tankW - 88, kSandTop - 8, 30);

  // Decor on right/center-right sand: Castle, Treasure Chest, or Both
  const int castleX = tankX + tankW - 76;
  if (decorIdx_ == 0 || decorIdx_ == 2 || level() >= 3) {
    fishart::drawSprite(renderer, fishart::kCastle, 18, castleX, kSandTop - 52, 3);
  }
  if (decorIdx_ == 1 || decorIdx_ == 2 || level() >= 3) {
    const int chestX = (decorIdx_ == 1 && level() < 3) ? castleX : (tankX + tankW - 148);
    const bool nearChest = (std::abs(fishX_ - chestX) < 60 && fishY_ > kSandTop - 100);
    fishart::drawSprite(renderer, nearChest ? fishart::kChestOpen : fishart::kChest, 16, chestX, kSandTop - 22, 2);
  }

  // Algae crew (Shrimp & Snail — Snail climbs Castle wall when near right edge!)
  fishart::drawSprite(renderer, fishart::kShrimp0, 14, shrimpX_, kSandTop - 16, 2, shrimpVx_ < 0);
  const int snailY = (snailX_ > castleX - 24) ? (kSandTop - 32 - ((animFrame_ & 2) ? 8 : 0)) : (kSandTop - 16);
  fishart::drawSprite(renderer, fishart::kSnail0, 14, snailX_, snailY, 2, snailVx_ < 0);

  // Poop / waste spots on sand
  for (int w = 0; w < pet_.waste; ++w) {
    fishart::drawSprite(renderer, fishart::kPoop, 8, kTankX + 135 + w * 48, kSandTop - 14, 2);
  }

  // Bubbles & food flakes
  auto drawBubble = [&](int bx, int by, int d) {
    renderer.fillRoundedRect(bx, by, d, d, d / 2, Color::Black);
    if (d >= 6) renderer.fillRoundedRect(bx + 2, by + 2, d - 4, d - 4, (d - 4) / 2, Color::White);
  };
  drawBubble(fishX_ + (fishVx_ > 0 ? 34 : -10), bubbleY_, 8);
  drawBubble(fishX_ + (fishVx_ > 0 ? 40 : -16), std::max(kWaterTop + 10, bubbleY_ - 26), 6);
  if (foodX_ >= 0 && foodY_ >= 0) {
    renderer.fillRect(foodX_ - 2, foodY_ - 2, 5, 5, true);
    renderer.fillRect(foodX_ + 8, foodY_ - 10, 4, 4, true);
  }
  if (toyX_ >= 0 && toyY_ >= 0) {
    renderer.fillRoundedRect(toyX_ - 7, toyY_ - 7, 14, 14, 7, Color::Black);
    renderer.fillRoundedRect(toyX_ - 4, toyY_ - 4, 8, 8, 4, Color::White);
  }

  // Main fish + Companion Guppy (Lvl 2+) + Companion Molly (Lvl 3+)
  drawMainFish(fishX_, fishY_, fishVx_, animFrame_);
  if (level() >= 2) {
    const auto& gout = (animFrame_ & 1) ? fishart::kGuppyOut1 : fishart::kGuppyOut0;
    fishart::drawOutlinedSprite(renderer, gout, fishart::kGuppyFill, 16, fish2X_, fish2Y_, 2, fish2Vx_ < 0);
  }
  if (level() >= 3) {
    fishart::drawOutlinedSprite(renderer, fishart::kMollyOut, fishart::kMollyFill, 16, fish3X_, fish3Y_, 2,
                                fish3Vx_ < 0);
  }
  if (level() >= 4) {
    const auto& pout = (heartFrames_ > 0) ? fishart::kPufferPuffedOut : fishart::kPufferOut;
    fishart::drawOutlinedSprite(renderer, pout, fishart::kPufferFill, 16, fish4X_, fish4Y_, 2, fish4Vx_ < 0);
  }
  if (level() >= 5) {
    fishart::drawOutlinedSprite(renderer, fishart::kCatfishOut, fishart::kCatfishFill, 16, fish5X_, kSandTop - 32, 2,
                                fish5Vx_ < 0);
  }

  // Behavior indicators: Zzz, Heart, Sick
  if (sleeping_) {
    renderer.drawText(UI_10_FONT_ID, fishX_ + 22, fishY_ - 24, "Zzz", true, EpdFontFamily::BOLD);
  } else if (heartFrames_ > 0) {
    fishart::drawSprite(renderer, fishart::kIconHeart, 12, fishX_ + 8, fishY_ - 26, 2);
  } else if (pet_.sick) {
    renderer.drawText(UI_10_FONT_ID, fishX_ + 10, fishY_ - 24, "!", true, EpdFontFamily::BOLD);
  }

  // Toast pill inside tank
  if (!statusMsg_.empty()) {
    const int tw = renderer.getTextWidth(UI_10_FONT_ID, statusMsg_.c_str(), EpdFontFamily::BOLD) + 20;
    renderer.fillRoundedRect(kTankX + 14, kWaterTop + 12, tw, 28, 6, Color::Black);
    renderer.drawText(UI_10_FONT_ID, kTankX + 24, kWaterTop + 16, statusMsg_.c_str(), false, EpdFontFamily::BOLD);
  }

  // Retro status footer inside bottom bezel: [ HAPPY ] [ ALGAE: 12% ] [ LVL 2 ]
  const int footY = kTankY + kTankH - kFooterH - 6;
  renderer.fillRect(innerX, footY, innerW, 2, true);
  const char* mood = pet_.sick ? "SICK!" : (sleeping_ ? "SLEEP" : (pet_.happy >= 60 ? "HAPPY" : "BORED"));
  char foot[64];
  std::snprintf(foot, sizeof(foot), "[ %s ]  [ ALGAE: %u%% ]  [ LVL %d ]", mood, unsigned(pet_.algae), level());
  const int fw = renderer.getTextWidth(UI_10_FONT_ID, foot, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, tankX + (tankW - fw) / 2, footY + 6, foot, true, EpdFontFamily::BOLD);

  // Compact 3-column stat bars below tank (zero wasted blank space!)
  const int colW = (W - 48 - 20) / 3;
  drawBar(24, 586, colW, "Hunger", pet_.hunger);
  drawBar(24 + colW + 10, 586, colW, "Happy", pet_.happy);
  drawBar(24 + 2 * (colW + 10), 586, colW, "Clean", static_cast<uint8_t>(100 - pet_.algae));

  char info[80];
  std::snprintf(info, sizeof(info), "%s | %lum | Care %lu | SleepScr:%s", toolName(toolIdx_),
                static_cast<unsigned long>(pet_.ageMinutes), static_cast<unsigned long>(pet_.carePoints),
                fishpet::sleepScreenLabel(pet_.sleepScreen));
  renderer.drawText(UI_10_FONT_ID, 24, 646, info, true);

  const auto labels = mappedInput.mapLabels("Exit", toolName(toolIdx_), "Prev", "Next");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  const bool doFull = (fastRefreshes_ == 0) || fullCleanOnce_;
  fullCleanOnce_ = false;
  renderer.displayBuffer(doFull ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  fastRefreshes_ = 1;
}
