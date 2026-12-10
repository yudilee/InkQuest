#pragma once

#include <GfxRenderer.h>
#include <HalStorage.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "FishPetSprites.h"
#include "fontIds.h"

namespace fishpet {

constexpr char kSavePath[] = "/.crosspoint/fishpet.dat";
constexpr uint8_t kMagic[4] = {'F', 'S', 'H', '2'};

inline const char* stageName(uint8_t s) {
  switch (s) {
    case 0: return "Egg";
    case 1: return "Baby Fry";
    case 2: return "Goldfish";
    case 3: return "Guppy";
    case 4: return "Betta Fish";
    case 5: return "Molly";
    default: return "Fish";
  }
}

inline void awardCare(uint32_t pts) {
  if (pts == 0) return;
  uint8_t buf[28];
  std::memset(buf, 0, sizeof(buf));
  bool loaded = false;
  HalFile rf;
  if (Storage.openFileForRead("FISH", kSavePath, rf)) {
    loaded = (rf.read(buf, sizeof(buf)) == sizeof(buf) && std::memcmp(buf, kMagic, 4) == 0);
    rf.close();
  }
  if (!loaded) {
    std::memcpy(buf, kMagic, 4);
    buf[4] = 0;   // Egg
    buf[5] = 80;  // hunger
    buf[6] = 12;  // algae
    buf[7] = 85;  // happy
  }
  uint32_t care = 0;
  std::memcpy(&care, buf + 16, 4);
  care += pts;
  std::memcpy(buf + 16, &care, 4);
  buf[7] = static_cast<uint8_t>(std::min<int>(100, int(buf[7]) + 2));

  HalFile wf;
  if (Storage.openFileForWrite("FISH", kSavePath, wf)) {
    wf.write(buf, sizeof(buf));
    wf.close();
  }
}

inline bool isSleepScreenEnabled() {
  uint8_t buf[28];
  HalFile rf;
  if (!Storage.openFileForRead("FISH", kSavePath, rf)) return false;
  const int n = rf.read(buf, sizeof(buf));
  rf.close();
  return n == sizeof(buf) && std::memcmp(buf, kMagic, 4) == 0 && buf[10] != 0;
}

inline void renderSleepScreen(GfxRenderer& r) {
  uint8_t buf[28];
  std::memset(buf, 0, sizeof(buf));
  bool ok = false;
  HalFile rf;
  if (Storage.openFileForRead("FISH", kSavePath, rf)) {
    ok = (rf.read(buf, sizeof(buf)) == sizeof(buf) && std::memcmp(buf, kMagic, 4) == 0);
    rf.close();
  }
  const uint8_t stage = ok ? std::min<uint8_t>(buf[4], 5) : 2;
  const uint8_t algae = ok ? std::min<uint8_t>(buf[6], 100) : 12;
  uint32_t care = 0;
  if (ok) std::memcpy(&care, buf + 16, 4);
  const int lvl = 1 + static_cast<int>(care / 8);

  const int W = r.getScreenWidth();
  const int tx = 16;
  const int ty = 80;
  const int tw = W - 32;
  const int th = 560;
  const int sandTop = ty + th - 64;

  r.clearScreen(0xFF);
  r.drawText(UI_12_FONT_ID, 20, 32, "Virtual Aquarium", true, EpdFontFamily::BOLD);
  const char* st = stageName(stage);
  const int stW = r.getTextWidth(UI_10_FONT_ID, st, EpdFontFamily::BOLD);
  r.drawText(UI_10_FONT_ID, W - 20 - stW, 38, st, true, EpdFontFamily::BOLD);

  r.drawRect(tx, ty, tw, th, 3, true);
  r.drawRect(tx + 5, ty + 5, tw - 10, th - 10, 1, true);

  // Subtle night dots + water line
  for (int ny = ty + 32; ny < sandTop - 10; ny += 16) {
    for (int nx = tx + 16 + ((ny & 4) ? 8 : 0); nx < tx + tw - 16; nx += 18) {
      r.drawPixel(nx, ny, true);
    }
  }
  for (int x = tx + 12; x < tx + tw - 20; x += 20) {
    r.drawLine(x, ty + 24, x + 10, ty + 26, 1, true);
    r.drawLine(x + 10, ty + 26, x + 18, ty + 24, 1, true);
  }

  // Textured sand + seaweed + castle + chest
  r.drawLine(tx + 6, sandTop, tx + tw - 6, sandTop, 2, true);
  for (int sy = sandTop + 5; sy < ty + th - 40; sy += 5) {
    for (int sx = tx + 12 + ((sy & 1) ? 4 : 0); sx < tx + tw - 12; sx += 9) {
      r.fillRect(sx, sy, 2, 2, true);
    }
  }
  for (int s = 0; s < 5; ++s) {
    const int sy = sandTop - 2 - s * 16;
    r.drawLine(tx + 36, sy, tx + 38, sy - 16, 2, true);
    r.fillRoundedRect(tx + ((s & 1) ? 40 : 24), sy - 12, 10, 5, 2, Color::Black);
  }
  fishart::drawSprite(r, fishart::kCastle, 18, tx + tw - 76, sandTop - 52, 3);
  if (lvl >= 3) fishart::drawSprite(r, fishart::kChest, 16, tx + tw - 142, sandTop - 22, 2);
  fishart::drawSprite(r, fishart::kShrimp0, 14, tx + 110, sandTop - 16, 2, false);
  fishart::drawSprite(r, fishart::kSnail0, 14, tx + 240, sandTop - 16, 2, false);

  // Sleeping main fish resting near sand with Zzz
  const int fx = tx + tw / 2 - 24;
  const int fy = sandTop - 52;
  const int sc = (lvl >= 3) ? 3 : 2;
  if (stage == 0) {
    fishart::drawSprite(r, fishart::kEgg, 10, tx + tw / 2 - 12, sandTop - 24, 2);
  } else if (stage == 1) {
    fishart::drawOutlinedSprite(r, fishart::kFryOut, fishart::kFryFill, 12, fx, fy, 2);
  } else if (stage == 3) {
    fishart::drawOutlinedSprite(r, fishart::kGuppyOut0, fishart::kGuppyFill, 16, fx, fy, sc);
  } else if (stage == 4) {
    fishart::drawOutlinedSprite(r, fishart::kBettaOut, fishart::kBettaFill, 16, fx, fy, sc);
  } else if (stage == 5) {
    fishart::drawOutlinedSprite(r, fishart::kMollyOut, fishart::kMollyFill, 16, fx, fy, sc);
  } else {
    fishart::drawOutlinedSprite(r, fishart::kGoldfishOut0, fishart::kGoldfishFill, 16, fx, fy, sc);
  }
  r.drawText(UI_12_FONT_ID, fx + 46, fy - 24, "Zzz", true, EpdFontFamily::BOLD);

  if (lvl >= 2) fishart::drawOutlinedSprite(r, fishart::kGuppyOut0, fishart::kGuppyFill, 16, tx + 110, sandTop - 92, 2);
  if (lvl >= 3) fishart::drawOutlinedSprite(r, fishart::kMollyOut, fishart::kMollyFill, 16, tx + 290, sandTop - 120, 2, true);
  if (lvl >= 4) fishart::drawOutlinedSprite(r, fishart::kPufferOut, fishart::kPufferFill, 16, tx + 180, ty + 170, 2);
  if (lvl >= 5) fishart::drawOutlinedSprite(r, fishart::kCatfishOut, fishart::kCatfishFill, 16, tx + 150, sandTop - 28, 2);

  // Footer
  const int footY = ty + th - 38;
  r.fillRect(tx + 6, footY, tw - 12, 2, true);
  char foot[64];
  std::snprintf(foot, sizeof(foot), "[ SLEEPING ]  [ ALGAE: %u%% ]  [ LVL %d ]", unsigned(algae), lvl);
  const int fw = r.getTextWidth(UI_10_FONT_ID, foot, EpdFontFamily::BOLD);
  r.drawText(UI_10_FONT_ID, tx + (tw - fw) / 2, footY + 6, foot, true, EpdFontFamily::BOLD);
  r.drawCenteredText(UI_10_FONT_ID, ty + th + 24, "Press Power to wake", true);
}

}  // namespace fishpet
