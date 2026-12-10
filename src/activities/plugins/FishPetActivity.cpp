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

const char* foodName(uint8_t t) {
  switch (t % 3) {
    case 0:
      return "Pellets";
    case 1:
      return "Bloodworms";
    default:
      return "Vitamins";
  }
}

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
    // Feed selected treat
    const int addH = (foodType_ == 0) ? 25 : (foodType_ == 1 ? 18 : 12);
    const int addHap = (foodType_ == 1) ? 15 : 6;
    const int addCln = (foodType_ == 2) ? 10 : 0;
    pet_.hunger = static_cast<uint8_t>(std::min(100, int(pet_.hunger) + addH));
    pet_.happy = static_cast<uint8_t>(std::min(100, int(pet_.happy) + addHap));
    pet_.clean = static_cast<uint8_t>(std::min(100, int(pet_.clean) + addCln));
    pet_.carePoints += (foodType_ == 2) ? 3 : 2;
    foodX_ = std::max(kTankX + 44, std::min(kTankX + kTankW - 44, fishX_ + (fishVx_ > 0 ? 40 : -40)));
    foodY_ = kTankY + 34;
    statusMsg_ = std::string("Fed ") + foodName(foodType_) + "!";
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
    // Play: drop pearl toy for fish to chase
    pet_.happy = static_cast<uint8_t>(std::min(100, int(pet_.happy) + 25));
    if (pet_.hunger > 5) pet_.hunger -= 3;
    pet_.carePoints += 2;
    heartFrames_ = 4;
    toyX_ = (fishX_ < kTankX + kTankW / 2) ? (kTankX + kTankW - 90) : (kTankX + 90);
    toyY_ = kTankY + 110;
    statusMsg_ = "Playing with pearl!";
    statusUntil_ = now + 2000;
    checkEvolution();
    saveState();
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::Down)) {
    // Cycle treat type
    const int dir = mappedInput.wasReleased(B::Down) ? 1 : 2;
    foodType_ = static_cast<uint8_t>((foodType_ + dir) % 3);
    statusMsg_ = std::string("Treat: ") + foodName(foodType_);
    statusUntil_ = now + 1800;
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
        if (std::abs(fishX_ - foodX_) < 26 && std::abs(fishY_ - foodY_) < 30) {
          foodX_ = -1;
          foodY_ = -1;
        } else if (foodY_ > kTankY + kTankH - 36) {
          foodX_ = -1;
          foodY_ = -1;
        }
      } else if (toyX_ >= 0) {
        fishVx_ = (toyX_ >= fishX_) ? 16 : -16;
        fishVy_ = (toyY_ >= fishY_) ? 10 : -10;
        fishX_ += fishVx_;
        fishY_ += fishVy_;
        if (std::abs(fishX_ - toyX_) < 28 && std::abs(fishY_ - toyY_) < 28) {
          toyX_ = -1;
          toyY_ = -1;
          heartFrames_ = 3;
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
    // Egg resting in a pebble nest
    const int ex = kTankX + kTankW / 2;
    const int ey = kTankY + kTankH - 42 + ((frame & 1) ? -1 : 0);
    renderer.fillRoundedRect(ex - 26, ey + 14, 18, 10, 5, Color::Black);
    renderer.fillRoundedRect(ex + 8, ey + 14, 18, 10, 5, Color::Black);
    renderer.fillRoundedRect(ex - 16, ey - 22, 32, 44, 16, Color::Black);
    renderer.fillRoundedRect(ex - 13, ey - 19, 26, 38, 13, Color::White);
    renderer.fillRoundedRect(ex - 7, ey - 8, 6, 6, 3, Color::Black);
    renderer.fillRoundedRect(ex + 2, ey + 2, 7, 7, 3, Color::Black);
    renderer.fillRoundedRect(ex - 4, ey + 10, 4, 4, 2, Color::Black);
    return;
  }

  const int scale = (pet_.stage == 1) ? 1 : (pet_.stage == 2 ? 2 : 3);
  const int bodyW = 26 + scale * 13;
  const int bodyH = 16 + scale * 8;
  const int bx = cx - bodyW / 2;
  const int by = cy - bodyH / 2;
  const int tailWag = (frame & 1) ? 5 : -5;

  // Tail fin (fanned rays from tail root)
  const int tailRootX = (dir > 0) ? (bx + 2) : (bx + bodyW - 2);
  const int tailTipX = (dir > 0) ? (bx - 16 - scale * 5) : (bx + bodyW + 16 + scale * 5);
  const int spread = bodyH / 2 + scale * 3;
  if (pet_.stage == 4) {
    // Crown Betta: wide flowing veil rays
    for (int r = -3; r <= 3; ++r) {
      renderer.drawLine(tailRootX, cy, tailTipX - dir * (std::abs(r) * 2), cy + r * (spread / 3) + tailWag, 3, true);
    }
    // Tall dorsal & ventral betta fins
    for (int f = -2; f <= 2; ++f) {
      renderer.drawLine(cx + f * 5, by + 2, cx - dir * 8 + f * 6, by - 14, 2, true);
      renderer.drawLine(cx + f * 4, by + bodyH - 2, cx - dir * 6 + f * 5, by + bodyH + 12, 2, true);
    }
  } else {
    // Forked / fan tail
    renderer.drawLine(tailRootX, cy, tailTipX, cy - spread + tailWag, 3, true);
    renderer.drawLine(tailRootX, cy, tailTipX + dir * 4, cy + tailWag / 2, 3, true);
    renderer.drawLine(tailRootX, cy, tailTipX, cy + spread + tailWag, 3, true);
    renderer.drawLine(tailTipX, cy - spread + tailWag, tailTipX + dir * 4, cy + tailWag / 2, 2, true);
    renderer.drawLine(tailTipX, cy + spread + tailWag, tailTipX + dir * 4, cy + tailWag / 2, 2, true);
  }

  // Dorsal & ventral fins
  if (pet_.stage != 4) {
    renderer.drawLine(cx - dir * 2, by + 2, cx - dir * (10 + scale * 2), by - 7 - scale, 2, true);
    renderer.drawLine(cx - dir * (10 + scale * 2), by - 7 - scale, cx - dir * (14 + scale * 2), by + 2, 2, true);
    renderer.drawLine(cx - dir * 4, by + bodyH - 2, cx - dir * 10, by + bodyH + 6, 2, true);
  }

  // Streamlined body
  renderer.fillRoundedRect(bx, by, bodyW, bodyH, bodyH / 2, Color::Black);
  if (pet_.stage == 3) {
    // Royal Koi: crisp white body with classic black koi spots + barbels
    renderer.fillRoundedRect(bx + 2, by + 2, bodyW - 4, bodyH - 4, (bodyH - 4) / 2, Color::White);
    renderer.fillRoundedRect(cx - 12, by + 3, 14, 10, 5, Color::Black);
    renderer.fillRoundedRect(cx + 5, by + bodyH - 13, 12, 9, 4, Color::Black);
    renderer.fillRoundedRect(cx - 2, by + bodyH / 2 - 4, 8, 8, 4, Color::Black);
    // Whiskers
    const int mouthX = (dir > 0) ? (bx + bodyW) : bx;
    renderer.drawLine(mouthX, cy + 3, mouthX + dir * 7, cy + 8, 1, true);
    renderer.drawLine(mouthX, cy + 4, mouthX + dir * 5, cy + 11, 1, true);
  } else {
    // Subtle belly highlight + pectoral fin
    renderer.fillRoundedRect(bx + 6, by + bodyH - 8, bodyW - 14, 5, 2, Color::White);
  }

  // Gill curve
  const int gillX = (dir > 0) ? (bx + bodyW - 15 - scale) : (bx + 15 + scale);
  renderer.drawLine(gillX, cy - bodyH / 4, gillX - dir * 3, cy, 1, pet_.stage == 3);
  renderer.drawLine(gillX - dir * 3, cy, gillX, cy + bodyH / 4, 1, pet_.stage == 3);

  // Expressive eye
  const int ex = (dir > 0) ? (bx + bodyW - 12) : (bx + 6);
  const int ey = cy - 4;
  if (pet_.stage == 3) {
    renderer.fillRoundedRect(ex, ey, 7, 7, 3, Color::Black);
    renderer.fillRoundedRect(ex + 2, ey + 2, 2, 2, 1, Color::White);
  } else {
    renderer.fillRoundedRect(ex, ey, 7, 7, 3, Color::White);
    renderer.fillRoundedRect(ex + (dir > 0 ? 3 : 1), ey + 2, 3, 3, 1, Color::Black);
  }
}

void FishPetActivity::drawBar(int x, int y, int w, const char* label, uint8_t val) const {
  renderer.drawText(UI_10_FONT_ID, x, y, label, true, EpdFontFamily::BOLD);
  char pct[16];
  std::snprintf(pct, sizeof(pct), "%u%%", unsigned(val));
  const int pw = renderer.getTextWidth(UI_10_FONT_ID, pct, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, x + w - pw, y, pct, true, EpdFontFamily::BOLD);

  const int barY = y + 27;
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

  // Tank frame with sleek aquarium hood & water rim
  renderer.fillRoundedRect(kTankX - 2, kTankY - 8, kTankW + 4, 14, 5, Color::Black);
  renderer.drawRect(kTankX, kTankY + 4, kTankW, kTankH - 4, 2, true);
  renderer.drawRect(kTankX + 4, kTankY + 8, kTankW - 8, kTankH - 12, 1, true);

  // Subtle top light shimmer & water surface wave
  for (int rx = kTankX + 60; rx < kTankX + kTankW - 60; rx += 90) {
    renderer.drawLine(rx, kTankY + 10, rx - 14, kTankY + 52, 1, true);
    renderer.drawLine(rx + 26, kTankY + 10, rx + 12, kTankY + 44, 1, true);
  }
  for (int x = kTankX + 10; x < kTankX + kTankW - 18; x += 20) {
    const int wy = kTankY + 26 + (((x / 20 + animFrame_) & 1) ? 3 : 0);
    renderer.drawLine(x, wy, x + 10, wy + (((animFrame_ & 1) == 0) ? 2 : -2), 1, true);
    renderer.drawLine(x + 10, wy + (((animFrame_ & 1) == 0) ? 2 : -2), x + 18, wy, 1, true);
  }

  // Textured sandy seabed (light stippled gravel instead of heavy black bar)
  const int sandTop = kTankY + kTankH - 32;
  renderer.drawLine(kTankX + 4, sandTop, kTankX + 120, sandTop - 6, 2, true);
  renderer.drawLine(kTankX + 120, sandTop - 6, kTankX + 260, sandTop + 2, 2, true);
  renderer.drawLine(kTankX + 260, sandTop + 2, kTankX + kTankW - 4, sandTop - 5, 2, true);
  for (int sy = sandTop + 4; sy < kTankY + kTankH - 6; sy += 5) {
    for (int sx = kTankX + 10 + ((sy & 1) ? 4 : 0); sx < kTankX + kTankW - 10; sx += 9) {
      renderer.fillRect(sx, sy, 2, 2, true);
    }
  }

  // Corner air stone / sponge filter on left
  const int airX = kTankX + 26;
  const int airY = sandTop - 16;
  renderer.fillRoundedRect(airX, airY, 22, 18, 4, Color::Black);
  renderer.fillRect(airX + 8, airY - 10, 6, 10, true);
  renderer.drawLine(airX + 11, kTankY + 8, airX + 11, airY - 10, 1, true);

  // Decorative cave/arch & smooth pebbles on right
  renderer.fillRoundedRect(kTankX + kTankW - 134, sandTop - 36, 62, 42, 20, Color::Black);
  renderer.fillRoundedRect(kTankX + kTankW - 118, sandTop - 20, 30, 26, 12, Color::White);
  renderer.drawRect(kTankX + kTankW - 160, sandTop - 8, 18, 12, 1, true);
  renderer.fillRoundedRect(kTankX + 150, sandTop - 6, 16, 10, 5, Color::Black);

  // Leafy aquatic plants
  const int sway = (animFrame_ & 1) ? 4 : -4;
  auto drawPlant = [&](int px, int heightSegs) {
    int curX = px;
    int curY = sandTop - 2;
    for (int seg = 0; seg < heightSegs; ++seg) {
      const int nx = px + ((seg & 1) ? sway : -sway / 2);
      const int ny = curY - 19;
      renderer.drawLine(curX, curY, nx, ny, 2, true);
      const int leafDir = (seg & 1) ? 1 : -1;
      renderer.fillRoundedRect(nx + (leafDir > 0 ? 2 : -15), ny + 4, 13, 6, 3, Color::Black);
      curX = nx;
      curY = ny;
    }
  };
  drawPlant(kTankX + 66, 6);
  drawPlant(kTankX + 92, 4);
  drawPlant(kTankX + kTankW - 44, 5);

  // Algae specks if tank needs cleaning
  if (pet_.clean < 65) {
    const int specks = (70 - int(pet_.clean)) / 4;
    for (int i = 0; i < specks; ++i) {
      const int ax = kTankX + 24 + ((i * 73) % (kTankW - 48));
      const int ay = kTankY + 40 + ((i * 47) % (kTankH - 80));
      renderer.fillRoundedRect(ax, ay, 4, 4, 2, Color::Black);
    }
  }

  // Round air bubbles rising from air stone
  auto drawBubble = [&](int bx, int by, int d) {
    renderer.fillRoundedRect(bx, by, d, d, d / 2, Color::Black);
    if (d >= 6) renderer.fillRoundedRect(bx + 2, by + 2, d - 4, d - 4, (d - 4) / 2, Color::White);
  };
  drawBubble(airX + 6, bubbleY_, 10);
  drawBubble(airX + 16, std::max(kTankY + 34, bubbleY_ - 38), 7);
  drawBubble(airX + 8, std::max(kTankY + 34, bubbleY_ - 68), 5);

  // Pearl toy (when playing)
  if (toyX_ >= 0 && toyY_ >= 0) {
    renderer.fillRoundedRect(toyX_ - 7, toyY_ - 7, 14, 14, 7, Color::Black);
    renderer.fillRoundedRect(toyX_ - 4, toyY_ - 4, 8, 8, 4, Color::White);
  }

  // Round food pellet
  if (foodX_ >= 0 && foodY_ >= 0) {
    renderer.fillRoundedRect(foodX_ - 4, foodY_ - 4, 8, 8, 4, Color::Black);
  }

  // Fish
  drawFish(fishX_, fishY_, fishVx_ >= 0 ? 1 : -1, animFrame_);

  // Cute pixel heart above fish when playing
  if (heartFrames_ > 0) {
    const int hx = fishX_;
    const int hy = fishY_ - 34;
    renderer.fillRoundedRect(hx - 8, hy, 8, 8, 4, Color::Black);
    renderer.fillRoundedRect(hx, hy, 8, 8, 4, Color::Black);
    renderer.drawLine(hx - 7, hy + 5, hx, hy + 12, 2, true);
    renderer.drawLine(hx + 7, hy + 5, hx, hy + 12, 2, true);
  }

  // Status toast inside tank top-left (28px tall so descenders never clip)
  if (!statusMsg_.empty()) {
    const int tw = renderer.getTextWidth(UI_10_FONT_ID, statusMsg_.c_str(), EpdFontFamily::BOLD) + 20;
    renderer.fillRoundedRect(kTankX + 12, kTankY + 32, tw, 28, 6, Color::Black);
    renderer.drawText(UI_10_FONT_ID, kTankX + 22, kTankY + 36, statusMsg_.c_str(), false, EpdFontFamily::BOLD);
  }

  // Stat bars (clean spacing: 27px label-to-bar, 56px per row)
  const int barX = 24;
  const int barW = W - 48;
  drawBar(barX, 476, barW, "Hunger", pet_.hunger);
  drawBar(barX, 532, barW, "Tank Cleanliness", pet_.clean);
  drawBar(barX, 588, barW, "Happiness", pet_.happy);

  char info[80];
  std::snprintf(info, sizeof(info), "Age: %lu min   Care: %lu   Treat: %s",
                static_cast<unsigned long>(pet_.ageMinutes), static_cast<unsigned long>(pet_.carePoints),
                foodName(foodType_));
  renderer.drawText(UI_10_FONT_ID, barX, 646, info, true);

  const auto labels = mappedInput.mapLabels("Exit", "Feed", "Clean", "Play");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  const bool doFull = (fastRefreshes_ == 0 || fastRefreshes_ >= 12);
  renderer.displayBuffer(doFull ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  fastRefreshes_ = doFull ? 1 : (fastRefreshes_ + 1);
}
