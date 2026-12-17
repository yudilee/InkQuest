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

// White-filled leaves with black outlines give the new broad-leaf plants a
// different silhouette from the existing black line-art Vallisneria/Rotala.
void drawWhiteLeaf(GfxRenderer& renderer, int x, int y, int w, int h) {
  if (w < 3 || h < 4) return;
  const int radius = std::min(std::min(w, h) / 3, 5);
  renderer.fillRoundedRect(x, y, w, h, radius, Color::White);
  renderer.drawRoundedRect(x, y, w, h, 1, radius, true);
  renderer.drawLine(x + w / 2, y + 3, x + w / 2, y + h - 3, 1, true);
}

void drawWhiteLeafPlant(GfxRenderer& renderer, int cx, int baseY, int leafW, int leafH, int count, int spread,
                        int heightStep, int sway) {
  for (int i = 0; i < count; ++i) {
    const int offset = (i - (count - 1) / 2) * spread;
    const int lx = cx + offset - leafW / 2 + (((i & 1) ? sway : -sway) / 3);
    const int ly = baseY - leafH - (i % 3) * heightStep + (std::abs(offset) / 3);
    renderer.drawLine(cx + offset / 3, baseY, lx + leafW / 2, ly + leafH - 2, 1, true);
    drawWhiteLeaf(renderer, lx, ly, leafW, leafH);
  }
}

void drawOutlinedBlade(GfxRenderer& renderer, int bx, int by, int mx, int my, int tx, int ty) {
  renderer.drawLine(bx, by, mx, my, 5, true);
  renderer.drawLine(mx, my, tx, ty, 3, true);
  renderer.drawLine(bx, by, mx, my, 3, false);
  renderer.drawLine(mx, my, tx, ty, 1, false);
  renderer.drawLine(bx, by, mx, my, 1, true);
}

void drawAmazonSword(GfxRenderer& renderer, int cx, int baseY, int sway) {
  const int s = sway / 2;
  drawOutlinedBlade(renderer, cx - 6, baseY, cx - 26 - s, baseY - 78, cx - 58 - s, baseY - 132);
  drawOutlinedBlade(renderer, cx - 2, baseY, cx - 10 + s, baseY - 94, cx - 22 + s, baseY - 174);
  drawOutlinedBlade(renderer, cx + 2, baseY, cx + 6 - s, baseY - 100, cx + 14 - s, baseY - 184);
  drawOutlinedBlade(renderer, cx + 5, baseY, cx + 28 + s, baseY - 72, cx + 58 + s, baseY - 136);
  drawOutlinedBlade(renderer, cx + 1, baseY, cx + 16 - s, baseY - 52, cx + 38 - s, baseY - 96);
}

void drawHairgrassClump(GfxRenderer& renderer, int cx, int baseY, int sway, int blades) {
  for (int i = 0; i < blades; ++i) {
    const int off = ((i * 13 + 7) % 41) - 20;
    const int h = 9 + ((i * 7 + 3) % 14);
    const int tipOff = (((i & 1) ? sway : -sway) / 2) + ((i * 5) % 5) - 2;
    renderer.drawLine(cx + off, baseY, cx + off + tipOff, baseY - h, 1, true);
  }
}

void drawHornwortCluster(GfxRenderer& renderer, int cx, int topY, int sway) {
  for (int i = 0; i < 3; ++i) {
    const int stemX = cx + (i - 1) * 8;
    const int len = 28 + ((i * 13 + 7) % 30);
    int prevX = stemX;
    int prevY = topY + 4;
    for (int t = 0; t < len; t += 8) {
      const int px = stemX + (((t / 8) & 1) ? sway / 2 : -sway / 2) + ((t * 3) % 5) - 2;
      const int py = topY + 6 + t;
      renderer.drawLine(prevX, prevY, px, py, 1, true);
      renderer.fillRoundedRect(px - 3, py - 1, 2, 3, 1, Color::Black);
      renderer.fillRoundedRect(px + 1, py, 2, 3, 1, Color::Black);
      renderer.fillRoundedRect(px - 1, py - 4, 2, 2, 1, Color::Black);
      prevX = px;
      prevY = py;
    }
  }
}

void drawRock(GfxRenderer& renderer, int x, int y, int w, int h, int radius) {
  renderer.fillRoundedRect(x, y, w, h, radius, Color::White);
  renderer.drawRoundedRect(x, y, w, h, 1, radius, true);
}

void drawDriftwoodArch(GfxRenderer& renderer, int bx, int baseY) {
  renderer.drawLine(bx, baseY, bx + 24, baseY - 48, 6, true);
  renderer.drawLine(bx + 24, baseY - 48, bx + 54, baseY - 84, 6, true);
  renderer.drawLine(bx + 54, baseY - 84, bx + 100, baseY - 94, 5, true);
  renderer.drawLine(bx + 100, baseY - 94, bx + 136, baseY - 78, 4, true);
  renderer.drawLine(bx + 38, baseY - 64, bx + 27, baseY - 108, 3, true);
  renderer.drawLine(bx + 38, baseY - 64, bx + 62, baseY - 110, 3, true);
  renderer.drawLine(bx + 84, baseY - 88, bx + 96, baseY - 116, 2, true);
  renderer.drawLine(bx - 12, baseY, bx + 10, baseY - 10, 4, true);
  renderer.drawLine(bx + 2, baseY, bx + 22, baseY - 6, 3, true);
  // Pale grain marks so the dark wood reads as driftwood.
  renderer.drawLine(bx + 5, baseY - 14, bx + 14, baseY - 31, 1, false);
  renderer.drawLine(bx + 28, baseY - 50, bx + 39, baseY - 70, 1, false);
  renderer.drawLine(bx + 58, baseY - 87, bx + 86, baseY - 93, 1, false);
  renderer.drawLine(bx + 104, baseY - 92, bx + 127, baseY - 80, 1, false);
}

void drawDragonStone(GfxRenderer& renderer, int x, int baseY) {
  drawRock(renderer, x, baseY - 24, 26, 24, 2);
  drawRock(renderer, x + 18, baseY - 34, 28, 34, 2);
  drawRock(renderer, x + 43, baseY - 22, 24, 22, 2);
  drawRock(renderer, x + 10, baseY - 12, 18, 12, 1);
  renderer.drawLine(x + 25, baseY - 30, x + 38, baseY - 14, 1, true);
  renderer.drawLine(x + 9, baseY - 20, x + 16, baseY - 10, 1, true);
  renderer.drawLine(x + 48, baseY - 17, x + 58, baseY - 8, 1, true);
}

void drawSlateCave(GfxRenderer& renderer, int x, int baseY) {
  drawRock(renderer, x, baseY - 18, 78, 20, 3);
  drawRock(renderer, x + 6, baseY - 34, 66, 20, 3);
  drawRock(renderer, x + 18, baseY - 46, 42, 16, 4);
  renderer.fillRoundedRect(x + 24, baseY - 22, 32, 22, 11, Color::Black);
  renderer.drawLine(x + 60, baseY - 30, x + 66, baseY - 22, 1, true);
  renderer.drawLine(x + 14, baseY - 28, x + 20, baseY - 22, 1, true);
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

  // Hardscape unlocked by rank: driftwood arch (4), dragon stone (7), and
  // the final slate cave (8). Kept behind the plants so roots overlap them.
  if (rank >= 4) drawDriftwoodArch(renderer, tankX + 84, sandTop - 2);
  if (rank >= 7) drawDragonStone(renderer, tankX + 36, sandTop - 2);
  if (rank >= 8) drawSlateCave(renderer, tankX + tankW * 37 / 100, sandTop - 2);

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

  // New plant species are layered behind the fish and spread across ranks:
  // Anubias (2), Amazon Sword (3), Java Fern (4), Hornwort (6), and
  // Cryptocoryne (7). Dwarf Hairgrass (5) is drawn as foreground cover.
  if (rank >= 2) drawWhiteLeafPlant(renderer, tankX + tankW * 26 / 100, sandTop - 2, 10, 19, 3, 9, 3, sway);
  if (rank >= 3) drawAmazonSword(renderer, tankX + tankW * 58 / 100, sandTop - 2, sway);
  if (rank >= 4) drawWhiteLeafPlant(renderer, tankX + 142, sandTop - 64, 6, 15, 4, 5, 2, sway);
  if (rank >= 6) {
    drawHornwortCluster(renderer, tankX + tankW * 30 / 100, waterTop, sway);
    drawHornwortCluster(renderer, tankX + tankW * 66 / 100, waterTop, sway);
  }
  if (rank >= 7) drawWhiteLeafPlant(renderer, tankX + tankW * 42 / 100, sandTop - 2, 7, 24, 4, 6, 4, sway);

  // Decor milestones: Castle at Rank 2, Treasure Chest at Rank 3, and both
  // at Rank 4+. Filter no longer cycles decor.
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

  // Dwarf Hairgrass is foreground cover along the sand.
  if (rank >= 5) {
    drawHairgrassClump(renderer, tankX + tankW * 34 / 100, sandTop - 1, sway, 16);
    drawHairgrassClump(renderer, tankX + tankW * 50 / 100, sandTop - 1, sway, 18);
    drawHairgrassClump(renderer, tankX + tankW * 64 / 100, sandTop - 1, sway, 16);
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
  // A one-pixel body bob (two display pixels at the 2x sprite grid) gives the
  // idle two-frame art a little life without a third bitmap.
  const int bob = (frame & 1) ? -1 : 0;
  fishart::drawStageSprite(renderer, species, growth, static_cast<uint8_t>(frame & 1), x, y + bob, 2, vx < 0);
}

void drawTankFishGroup(GfxRenderer& renderer, const PetState& pet, uint8_t species, uint8_t count, GroupKind kind,
                       int leaderX, int leaderY, int vx, int frame, const AquariumLayout& layout) {
  if (count == 0) return;
  const uint8_t growth = (pet.growth < GrowthCount) ? pet.growth : Egg;
  const int spriteW = fishart::stageDisplayWidth(species, growth);
  const int spriteH = fishart::stageDisplayHeight(species, growth);
  const int maxX = std::max(layout.tankX + 6, layout.tankX + layout.tankW - 6 - spriteW);
  const int maxY = std::max(layout.waterTop + 4, layout.sandTop - 2 - spriteH);
  const bool facingLeft = vx < 0;
  const int draws = std::max(1, static_cast<int>(count));
  for (int member = draws - 1; member >= 0; --member) {
    int dx = 0;
    int dy = 0;
    groupFormationOffset(kind, static_cast<uint8_t>(member), facingLeft, dx, dy);
    const int mx = (std::max(layout.tankX + 6, std::min(maxX, leaderX + dx)));
    const int my = (std::max(layout.waterTop + 4, std::min(maxY, leaderY + dy)));
    drawTankFish(renderer, pet, species, mx, my, vx, frame + member);
  }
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
