#include "FishPetScene.h"

#include <algorithm>
#include <cstdio>

#include "FishPetSprites.h"
#include "FishPetStageSprites.h"
#include "fontIds.h"

namespace fishpet {

namespace {
void drawRotala(GfxRenderer& renderer, int px, int sandTop, int segs, int sway) {
  int cx = px;
  int cy = sandTop - 2;
  for (int s = 0; s < segs; ++s) {
    const int nx = px + ((s & 1) ? (sway / 2) : -(sway / 2));
    const int ny = cy - 14;
    renderer.drawLine(cx, cy, nx, ny, 2, true);
    renderer.fillRoundedRect(nx - 9, ny + 3, 8, 4, 2, Color::Black);
    renderer.fillRoundedRect(nx + 2, ny + 3, 8, 4, 2, Color::Black);
    cx = nx;
    cy = ny;
  }
}

void drawMoss(GfxRenderer& renderer, int mx, int my, int mw) {
  renderer.fillRoundedRect(mx, my, mw, 10, 5, Color::Black);
  for (int sx = mx + 3; sx < mx + mw - 3; sx += 5) {
    renderer.drawPixel(sx, my + 3, false);
    renderer.drawPixel(sx + 2, my + 6, false);
  }
}

void drawVallisneria(GfxRenderer& renderer, int bx, int sandTop, int bh, int sway) {
  int cx = bx;
  int cy = sandTop - 2;
  for (int seg = 0; seg < bh / 22; ++seg) {
    const int nx = bx + ((seg & 1) ? sway : -sway / 2);
    const int ny = cy - 22;
    renderer.drawLine(cx, cy, nx, ny, 2, true);
    cx = nx;
    cy = ny;
  }
}

void drawGlassSmudges(GfxRenderer& renderer, const AquariumLayout& layout, uint8_t algae) {
  if (algae <= 50) return;
  const int smudges = (static_cast<int>(algae) - 45) / 5;
  for (int i = 0; i < smudges; ++i) {
    const int ax = layout.tankX + 20 + ((i * 89) % (layout.tankW - 48));
    const int ay = layout.waterTop + 20 + ((i * 53) % (layout.sandTop - layout.waterTop - 50));
    renderer.drawLine(ax, ay, ax + 6, ay - 4, 1, true);
    renderer.drawPixel(ax + 3, ay + 2, true);
  }
}
}  // namespace

void drawAquariumEnvironment(GfxRenderer& renderer, const AquariumLayout& layout, const PetState& pet, uint8_t rank,
                             int animFrame, bool lightOn, const AquariumCrew& crew, int mainFishX, int mainFishY) {
  const int tankX = layout.tankX;
  const int tankY = layout.tankY;
  const int tankW = layout.tankW;
  const int tankH = layout.tankH;
  const int innerX = layout.innerX;
  const int innerW = layout.innerW;
  const int waterTop = layout.waterTop;
  const int sandTop = layout.sandTop;

  // Retro double pixel-art bezel.
  renderer.drawRect(tankX, tankY, tankW, tankH, 3, true);
  renderer.drawRect(tankX + 5, tankY + 5, tankW - 10, tankH - 10, 1, true);

  // Night tint dots when the tank light is OFF.
  if (!lightOn) {
    for (int ny = waterTop + 8; ny < sandTop - 4; ny += 12) {
      for (int nx = tankX + 14 + ((ny & 4) ? 6 : 0); nx < tankX + tankW - 14; nx += 14) {
        renderer.drawPixel(nx, ny, true);
      }
    }
  }
  drawGlassSmudges(renderer, layout, pet.algae);

  // Water surface wave.
  for (int x = tankX + 12; x < tankX + tankW - 20; x += 20) {
    const int wy = waterTop + (((x / 20 + animFrame) & 1) ? 2 : 0);
    renderer.drawLine(x, wy, x + 10, wy + (((animFrame & 1) == 0) ? 2 : -2), 1, true);
    renderer.drawLine(x + 10, wy + (((animFrame & 1) == 0) ? 2 : -2), x + 18, wy, 1, true);
  }

  // Textured sandy seabed.
  renderer.drawLine(tankX + 6, sandTop, tankX + 140, sandTop - 4, 2, true);
  renderer.drawLine(tankX + 140, sandTop - 4, tankX + 290, sandTop + 2, 2, true);
  renderer.drawLine(tankX + 290, sandTop + 2, tankX + tankW - 6, sandTop - 4, 2, true);
  for (int sy = sandTop + 4; sy < layout.footerY - 2; sy += 5) {
    for (int sx = tankX + 12 + ((sy & 1) ? 4 : 0); sx < tankX + tankW - 12; sx += 9) {
      renderer.fillRect(sx, sy, 2, 2, true);
    }
  }

  // Plants: tall Vallisneria, bushy Rotala, and Java Moss cushions.
  const int sway = (animFrame & 1) ? 4 : -4;
  for (int b = 0; b < 3; ++b) {
    const int bx = tankX + 24 + b * 11;
    const int bh = 110 + (b % 2) * 35;
    drawVallisneria(renderer, bx, sandTop, bh, sway);
  }
  drawRotala(renderer, tankX + 76, sandTop, 6, sway);
  drawRotala(renderer, tankX + tankW - 104, sandTop, 5, sway);
  drawMoss(renderer, tankX + 102, sandTop - 8, 32);
  drawMoss(renderer, tankX + tankW - 88, sandTop - 8, 30);

  // Decor milestones: Castle at Rank 2, Treasure Chest at Rank 3, both at
  // Rank 4+, and an extra plant arrangement at Rank 5. Filter no longer
  // cycles decor.
  const bool castleVisible = (rank == 2) || (rank >= 4);
  const bool chestVisible = (rank >= 3);
  const int castleX = tankX + tankW - 76;
  if (castleVisible) {
    fishart::drawSpriteRuns(renderer, fishart::kCastle, 18, castleX, sandTop - 52, 3, false, true);
  }
  if (chestVisible) {
    const int chestX = tankX + tankW - 148;
    const bool nearChest = (std::abs(mainFishX - chestX) < 60) && (mainFishY > sandTop - 100);
    fishart::drawSpriteRuns(renderer, nearChest ? fishart::kChestOpen : fishart::kChest, 16, chestX, sandTop - 22, 2,
                            false, true);
  }
  if (rank >= 5) {
    drawVallisneria(renderer, tankX + tankW / 2 - 72, sandTop, 160, sway);
    drawRotala(renderer, tankX + 132, sandTop, 7, sway);
  }

  // Algae crew (shrimp and snail). The snail climbs the castle wall when near it.
  fishart::drawSpriteRuns(renderer, fishart::kShrimp0, 14, crew.shrimpX, sandTop - 16, 2, crew.shrimpVx < 0, true);
  const int castleBase = castleX - 24;
  const int snailY =
      (castleVisible && crew.snailX > castleBase) ? (sandTop - 32 - ((animFrame & 2) ? 8 : 0)) : (sandTop - 16);
  fishart::drawSpriteRuns(renderer, fishart::kSnail0, 14, crew.snailX, snailY, 2, crew.snailVx < 0, true);

  // Waste spots.
  for (int w = 0; w < pet.waste; ++w) {
    fishart::drawSpriteRuns(renderer, fishart::kPoop, 8, tankX + 135 + w * 48, sandTop - 14, 2, false, true);
  }
}

void drawTankFish(GfxRenderer& renderer, const PetState& pet, uint8_t species, int x, int y, int vx, int frame) {
  const uint8_t growth = (pet.growth < GrowthCount) ? pet.growth : Egg;
  fishart::drawStageSprite(renderer, species, growth, static_cast<uint8_t>(frame & 1), x, y, 2, vx < 0);
}

void drawTankFooter(GfxRenderer& renderer, const AquariumLayout& layout, const char* text) {
  renderer.fillRect(layout.innerX, layout.footerY, layout.innerW, 2, true);
  char clipped[96];
  std::snprintf(clipped, sizeof(clipped), "%s", text ? text : "");
  const int fw = renderer.getTextWidth(UI_10_FONT_ID, clipped, EpdFontFamily::BOLD);
  if (fw > layout.innerW - 8) {
    renderer.drawText(UI_10_FONT_ID, layout.innerX + 4, layout.footerY + 6, clipped, true, EpdFontFamily::BOLD);
    return;
  }
  renderer.drawText(UI_10_FONT_ID, layout.tankX + (layout.tankW - fw) / 2, layout.footerY + 6, clipped, true,
                    EpdFontFamily::BOLD);
}

void drawGrowthPips(GfxRenderer& renderer, int x, int y, uint8_t growth) {
  for (int i = 0; i < GrowthCount; ++i) {
    const int px = x + i * 12;
    if (i <= growth) {
      renderer.fillRect(px + 1, y + 1, 7, 7, true);
      if (i == growth) renderer.drawRect(px - 1, y - 1, 11, 11, 2, true);
    } else {
      renderer.drawRect(px + 1, y + 1, 7, 7, 1, true);
    }
  }
}

}  // namespace fishpet
