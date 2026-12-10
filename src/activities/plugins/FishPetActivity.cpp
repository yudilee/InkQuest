#include "FishPetActivity.h"

#include <HalDisplay.h>
#include <HalStorage.h>
#include <MappedInputManager.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "components/UITheme.h"

namespace {
constexpr char kPetSavePath[] = "/.crosspoint/fishpet.dat";
constexpr uint8_t kMagic[4] = {'F', 'S', 'H', '1'};
constexpr int kTankX = 20;
constexpr int kTankY = 82;
constexpr int kTankW = 440;
constexpr int kTankH = 380;

const char* stageName(uint8_t stage) {
  switch (stage) {
    case 0:
      return "Egg";
    case 1:
      return "Fry";
    case 2:
      return "Juvenile";
    case 3:
      return "Royal Koi";
    case 4:
      return "Crown Betta";
    default:
      return "Fish";
  }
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
  uint8_t buf[24];
  const int n = f.read(buf, sizeof(buf));
  f.close();
  if (n != sizeof(buf) || std::memcmp(buf, kMagic, 4) != 0) return;
  pet_.stage = std::min<uint8_t>(buf[4], 4);
  pet_.hunger = std::min<uint8_t>(buf[5], 100);
  pet_.clean = std::min<uint8_t>(buf[6], 100);
  pet_.happy = std::min<uint8_t>(buf[7], 100);
  std::memcpy(&pet_.ageMinutes, buf + 8, 4);
  std::memcpy(&pet_.carePoints, buf + 12, 4);
  std::memcpy(&pet_.lastSavedSec, buf + 16, 8);
}

void FishPetActivity::saveState() const {
  uint8_t buf[24];
  std::memcpy(buf, kMagic, 4);
  buf[4] = pet_.stage;
  buf[5] = pet_.hunger;
  buf[6] = pet_.clean;
  buf[7] = pet_.happy;
  std::memcpy(buf + 8, &pet_.ageMinutes, 4);
  std::memcpy(buf + 12, &pet_.carePoints, 4);
  const time_t now = std::time(nullptr);
  const uint64_t sec = (now > 1700000000) ? static_cast<uint64_t>(now) : pet_.lastSavedSec;
  std::memcpy(buf + 16, &sec, 8);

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
  const uint32_t decayC = std::min<uint32_t>(80, addMins / 30);
  pet_.hunger = (pet_.hunger > decayH) ? static_cast<uint8_t>(pet_.hunger - decayH) : 10;
  pet_.clean = (pet_.clean > decayC) ? static_cast<uint8_t>(pet_.clean - decayC) : 15;
  pet_.happy = (pet_.happy > decayC) ? static_cast<uint8_t>(pet_.happy - decayC) : 15;
}

void FishPetActivity::checkEvolution() {
  if (pet_.stage == 0 && (pet_.carePoints >= 3 || pet_.ageMinutes >= 2)) {
    pet_.stage = 1;
    statusMsg_ = "Your egg hatched!";
    statusUntil_ = millis() + 2500;
  } else if (pet_.stage == 1 && (pet_.carePoints >= 10 || pet_.ageMinutes >= 60)) {
    pet_.stage = 2;
    statusMsg_ = "Grew into Juvenile!";
    statusUntil_ = millis() + 2500;
  } else if (pet_.stage == 2 && (pet_.carePoints >= 25 || pet_.ageMinutes >= 60 * 12)) {
    pet_.stage = (pet_.clean >= 75) ? 3 : 4;
    statusMsg_ = std::string("Evolved: ") + stageName(pet_.stage) + "!";
    statusUntil_ = millis() + 3000;
  }
}

void FishPetActivity::loop() {
  using B = MappedInputManager::Button;
  const unsigned long now = millis();

  if (mappedInput.wasReleased(B::Back)) {
    finish();
    return;
  }
  if (mappedInput.wasReleased(B::Confirm)) {
    // Feed
    pet_.hunger = static_cast<uint8_t>(std::min(100, int(pet_.hunger) + 25));
    pet_.happy = static_cast<uint8_t>(std::min(100, int(pet_.happy) + 5));
    pet_.carePoints += 2;
    foodX_ = std::max(kTankX + 40, std::min(kTankX + kTankW - 40, fishX_ + (fishVx_ > 0 ? 35 : -35)));
    foodY_ = kTankY + 34;
    statusMsg_ = "Yum! Fed fish";
    statusUntil_ = now + 2000;
    checkEvolution();
    saveState();
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(B::Left)) {
    // Clean tank
    pet_.clean = static_cast<uint8_t>(std::min(100, int(pet_.clean) + 35));
    pet_.carePoints += 2;
    statusMsg_ = "Tank sparkling clean!";
    statusUntil_ = now + 2000;
    checkEvolution();
    saveState();
    requestUpdate(true);
    return;
  }
  if (mappedInput.wasReleased(B::Right)) {
    // Play / tap glass
    pet_.happy = static_cast<uint8_t>(std::min(100, int(pet_.happy) + 25));
    if (pet_.hunger > 5) pet_.hunger -= 3;
    pet_.carePoints += 2;
    heartFrames_ = 4;
    fishVx_ = -fishVx_;
    statusMsg_ = "Fish is happy!";
    statusUntil_ = now + 2000;
    checkEvolution();
    saveState();
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::Down)) {
    // Gentle status refresh / tap
    statusMsg_ = std::string(stageName(pet_.stage)) + " • Care " + std::to_string(pet_.carePoints);
    statusUntil_ = now + 2000;
    requestUpdate();
    return;
  }

  if (!statusMsg_.empty() && statusUntil_ != 0 && now >= statusUntil_) {
    statusMsg_.clear();
    statusUntil_ = 0;
  }

  if (now - lastStepAt_ >= 750) {
    lastStepAt_ = now;
    ++animFrame_;
    if (heartFrames_ > 0) --heartFrames_;

    // Move fish
    if (pet_.stage > 0) {
      if (foodX_ >= 0) {
        fishVx_ = (foodX_ >= fishX_) ? 16 : -16;
        fishX_ += fishVx_;
        foodY_ += 12;
        if (std::abs(fishX_ - foodX_) < 24 && std::abs(fishY_ - foodY_) < 30) {
          foodX_ = -1;
          foodY_ = -1;
        } else if (foodY_ > kTankY + kTankH - 28) {
          foodX_ = -1;
          foodY_ = -1;
        }
      } else {
        fishX_ += fishVx_;
        fishY_ += fishVy_;
      }
      if (fishX_ < kTankX + 54) {
        fishX_ = kTankX + 54;
        fishVx_ = std::abs(fishVx_);
      } else if (fishX_ > kTankX + kTankW - 54) {
        fishX_ = kTankX + kTankW - 54;
        fishVx_ = -std::abs(fishVx_);
      }
      if (fishY_ < kTankY + 60) {
        fishY_ = kTankY + 60;
        fishVy_ = std::abs(fishVy_);
      } else if (fishY_ > kTankY + kTankH - 58) {
        fishY_ = kTankY + kTankH - 58;
        fishVy_ = -std::abs(fishVy_);
      }
    }

    bubbleY_ -= 24;
    if (bubbleY_ < kTankY + 36) bubbleY_ = kTankY + kTankH - 34;

    if (animFrame_ % 20 == 0) {
      pet_.ageMinutes += 1;
      if (pet_.hunger > 0) --pet_.hunger;
      if (pet_.clean > 0 && animFrame_ % 40 == 0) --pet_.clean;
      if (pet_.happy > 0 && animFrame_ % 40 == 0) --pet_.happy;
      checkEvolution();
    }
    requestUpdate();
  }
}

void FishPetActivity::drawFish(int cx, int cy, int dir, int frame) const {
  if (pet_.stage == 0) {
    // Egg resting on sand
    const int ex = kTankX + kTankW / 2;
    const int ey = kTankY + kTankH - 42 + ((frame & 1) ? -1 : 0);
    renderer.fillRoundedRect(ex - 16, ey - 22, 32, 44, 16, Color::Black);
    renderer.fillRoundedRect(ex - 13, ey - 19, 26, 38, 13, Color::White);
    renderer.fillRect(ex - 5, ey - 6, 4, 4, true);
    renderer.fillRect(ex + 3, ey + 4, 5, 5, true);
    return;
  }

  const int scale = (pet_.stage == 1) ? 1 : (pet_.stage == 2 ? 2 : 3);
  const int bodyW = 24 + scale * 12;
  const int bodyH = 14 + scale * 7;
  const int bx = cx - bodyW / 2;
  const int by = cy - bodyH / 2;
  const int tailWag = (frame & 1) ? 4 : -4;

  // Body
  renderer.fillRoundedRect(bx, by, bodyW, bodyH, bodyH / 2, Color::Black);
  if (pet_.stage == 3) {
    // Royal Koi white belly + spots
    renderer.fillRoundedRect(bx + 4, by + 3, bodyW - 8, bodyH - 6, (bodyH - 6) / 2, Color::White);
    renderer.fillRect(cx - 8, by + 4, 10, 8, true);
    renderer.fillRect(cx + 4, by + bodyH - 12, 8, 7, true);
  }

  // Tail fin
  const int tx = (dir > 0) ? (bx - 12 - scale * 3) : (bx + bodyW);
  const int tw = 12 + scale * 3;
  renderer.fillRect(tx, cy - bodyH / 3 + tailWag, tw, (bodyH * 2) / 3, true);
  if (pet_.stage == 4) {
    // Crown Betta flowing fins
    renderer.fillRect(tx - 6, cy - bodyH / 2 + tailWag, 8, bodyH, true);
    renderer.fillRect(cx - bodyW / 4, by - 10, bodyW / 2, 10, true);
  } else if (scale >= 2) {
    // Dorsal fin
    renderer.fillRect(cx - 8, by - 6, 16, 6, true);
  }

  // Eye
  const int ex = (dir > 0) ? (bx + bodyW - 10) : (bx + 6);
  const bool eyeWhite = (pet_.stage != 3);
  renderer.fillRect(ex, cy - 3, 5, 5, !eyeWhite);
  renderer.fillRect(ex + 1, cy - 2, 3, 3, eyeWhite);
}

void FishPetActivity::drawBar(int x, int y, int w, const char* label, uint8_t val) const {
  renderer.drawText(UI_10_FONT_ID, x, y, label, true, EpdFontFamily::BOLD);
  char pct[16];
  std::snprintf(pct, sizeof(pct), "%u%%", unsigned(val));
  const int pw = renderer.getTextWidth(UI_10_FONT_ID, pct, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, x + w - pw, y, pct, true, EpdFontFamily::BOLD);

  const int barY = y + 24;
  const int barH = 14;
  renderer.drawRect(x, barY, w, barH, 1, true);
  const int fillW = (std::max(0, w - 4) * int(val)) / 100;
  if (fillW > 0) {
    renderer.fillRect(x + 2, barY + 2, fillW, barH - 4, true);
  }
}

void FishPetActivity::render(RenderLock&&) {
  const int W = renderer.getScreenWidth();
  renderer.clearScreen(0xFF);

  GUI.drawDisplayStatusBar(renderer, UITheme::getHeaderRect(renderer, 0).y);
  renderer.drawText(UI_12_FONT_ID, 20, 32, "E-Ink Aquarium", true, EpdFontFamily::BOLD);
  const char* st = stageName(pet_.stage);
  const int stW = renderer.getTextWidth(UI_10_FONT_ID, st, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, W - 20 - stW, 38, st, true, EpdFontFamily::BOLD);
  renderer.fillRect(20, 70, W - 40, 2, true);

  // Tank border
  renderer.drawRect(kTankX, kTankY, kTankW, kTankH, 2, true);

  // Water surface wave
  for (int x = kTankX + 6; x < kTankX + kTankW - 12; x += 18) {
    const int wy = kTankY + 22 + (((x / 18 + animFrame_) & 1) ? 2 : 0);
    renderer.fillRect(x, wy, 12, 2, true);
  }

  // Sandy bottom + rocks
  renderer.fillRect(kTankX + 2, kTankY + kTankH - 22, kTankW - 4, 20, true);
  renderer.fillRoundedRect(kTankX + 34, kTankY + kTankH - 34, 34, 18, 8, Color::Black);
  renderer.fillRoundedRect(kTankX + kTankW - 76, kTankY + kTankH - 30, 28, 14, 6, Color::Black);

  // Swaying seaweed
  const int sway = (animFrame_ & 1) ? 4 : -4;
  for (int seg = 0; seg < 6; ++seg) {
    const int sy = kTankY + kTankH - 32 - seg * 16;
    const int sx1 = kTankX + 50 + ((seg & 1) ? sway : 0);
    const int sx2 = kTankX + kTankW - 60 + ((seg & 1) ? -sway : 0);
    renderer.fillRect(sx1, sy, 6, 14, true);
    renderer.fillRect(sx2, sy, 6, 14, true);
  }

  // Algae specks if tank needs cleaning
  if (pet_.clean < 65) {
    const int specks = (70 - int(pet_.clean)) / 4;
    for (int i = 0; i < specks; ++i) {
      const int ax = kTankX + 24 + ((i * 73) % (kTankW - 48));
      const int ay = kTankY + 40 + ((i * 47) % (kTankH - 80));
      renderer.fillRect(ax, ay, 4, 4, true);
    }
  }

  // Bubbles
  renderer.drawRect(kTankX + 64, bubbleY_, 8, 8, 1, true);
  renderer.drawRect(kTankX + 76, std::max(kTankY + 30, bubbleY_ - 36), 6, 6, 1, true);

  // Food pellet
  if (foodX_ >= 0 && foodY_ >= 0) {
    renderer.fillRect(foodX_ - 3, foodY_ - 3, 7, 7, true);
  }

  // Fish
  drawFish(fishX_, fishY_, fishVx_ >= 0 ? 1 : -1, animFrame_);

  // Happy indicator
  if (heartFrames_ > 0) {
    renderer.fillRect(fishX_ - 8, fishY_ - 34, 16, 14, true);
    renderer.drawText(UI_10_FONT_ID, fishX_ - 4, fishY_ - 36, "+", false, EpdFontFamily::BOLD);
  }

  // Status toast inside tank top-left
  if (!statusMsg_.empty()) {
    const int tw = renderer.getTextWidth(UI_10_FONT_ID, statusMsg_.c_str(), EpdFontFamily::BOLD) + 20;
    renderer.fillRect(kTankX + 10, kTankY + 32, tw, 24, true);
    renderer.drawText(UI_10_FONT_ID, kTankX + 20, kTankY + 36, statusMsg_.c_str(), false, EpdFontFamily::BOLD);
  }

  // Stat bars
  const int barX = 24;
  const int barW = W - 48;
  drawBar(barX, 480, barW, "Hunger", pet_.hunger);
  drawBar(barX, 532, barW, "Tank Cleanliness", pet_.clean);
  drawBar(barX, 584, barW, "Happiness", pet_.happy);

  char info[64];
  std::snprintf(info, sizeof(info), "Age: %lu min   Care Points: %lu",
                static_cast<unsigned long>(pet_.ageMinutes), static_cast<unsigned long>(pet_.carePoints));
  renderer.drawText(UI_10_FONT_ID, barX, 640, info, true);

  const auto labels = mappedInput.mapLabels("Exit", "Feed", "Clean", "Play");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  const bool doFull = (fastRefreshes_ == 0 || fastRefreshes_ >= 12);
  renderer.displayBuffer(doFull ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  fastRefreshes_ = doFull ? 1 : (fastRefreshes_ + 1);
}
