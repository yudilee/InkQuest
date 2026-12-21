#include "FishPetScene.h"

#include <algorithm>
#include <cstdio>

#include "FishPetRareSprites.h"
#include "FishPetScenerySprites.h"
#include "FishPetSprites.h"
#include "FishPetStageSprites.h"
#include "fontIds.h"

namespace fishpet {

namespace {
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

void drawOutlinedBubble(GfxRenderer& renderer, int x, int y, int diameter) {
  renderer.fillRoundedRect(x, y, diameter, diameter, diameter / 2, Color::Black);
  if (diameter >= 6) {
    renderer.fillRoundedRect(x + 2, y + 2, diameter - 4, diameter - 4, (diameter - 4) / 2, Color::White);
  }
}
}  // namespace

void drawAquariumEnvironment(GfxRenderer& renderer, const AquariumLayout& layout, const PetState& pet, uint8_t rank,
                             int animFrame, bool lightOn, const AquariumCrew& crew, int mainFishX, int mainFishY) {
  const int tankX = layout.tankX;
  const int tankY = layout.tankY;
  const int tankW = layout.tankW;
  const int tankH = layout.tankH;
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

  // 4-phase undulating water surface wave.
  static constexpr int kWaveOffset[4] = {0, 2, 0, -2};
  for (int x = tankX + 12; x < tankX + tankW - 20; x += 20) {
    const int phase = ((x / 20) + animFrame) & 3;
    const int wy = waterTop + kWaveOffset[phase];
    const int midY = waterTop + kWaveOffset[(phase + 1) & 3];
    renderer.drawLine(x, wy, x + 10, midY, 1, true);
    renderer.drawLine(x + 10, midY, x + 18, wy, 1, true);
  }

  // Textured seabed using the active substrate style.
  renderer.drawLine(tankX + 6, sandTop, tankX + 140, sandTop - 4, 2, true);
  renderer.drawLine(tankX + 140, sandTop - 4, tankX + 290, sandTop + 2, 2, true);
  renderer.drawLine(tankX + 290, sandTop + 2, tankX + tankW - 6, sandTop - 4, 2, true);
  const uint8_t subStyle = substrateStyle(pet);
  if (subStyle == SubstrateDarkGravel) {
    for (int sy = sandTop + 3; sy < layout.footerY - 2; sy += 4) {
      for (int sx = tankX + 9 + ((sy & 1) ? 3 : 0); sx < tankX + tankW - 9; sx += 5) {
        renderer.fillRect(sx, sy, 3, 2, true);
      }
    }
  } else if (subStyle == SubstratePebbles) {
    for (int sy = sandTop + 4; sy < layout.footerY - 4; sy += 8) {
      for (int sx = tankX + 12 + (((sy / 8) & 1) ? 8 : 0); sx < tankX + tankW - 14; sx += 16) {
        renderer.drawRoundedRect(sx, sy, 9, 5, 1, 2, true);
      }
    }
  } else if (subStyle == SubstrateZenWhite) {
    // Raked Zen garden lines across bright white sand.
    for (int sy = sandTop + 6; sy < layout.footerY - 2; sy += 6) {
      renderer.drawLine(tankX + 10, sy, tankX + tankW - 10, sy, 1, true);
    }
  } else {
    for (int sy = sandTop + 4; sy < layout.footerY - 2; sy += 5) {
      for (int sx = tankX + 12 + ((sy & 1) ? 4 : 0); sx < tankX + tankW - 12; sx += 9) {
        renderer.fillRect(sx, sy, 2, 2, true);
      }
    }
  }

  // Hardscape unlocked by rank: driftwood arch (4), dragon stone (7), and
  // the final slate cave (8). Kept behind plants and fish.
  const int driftwoodX = tankX + 86;
  const int driftwoodY = sandTop - fishart::kDriftwoodArch.height + 2;
  if (isRareVisible(pet, RareTorii)) {
    // Badge rare Mini Torii Gate sits behind plants with clean breathing room left of the castle.
    fishart::drawOutlinedPackedSprite(renderer, fishart::kRareTorii, tankX + tankW * 64 / 100,
                                      sandTop - fishart::kRareTorii.height + 3, 1, false);
  }
  if (rank >= 4) {
    fishart::drawOutlinedPackedSprite(renderer, fishart::kDriftwoodArch, driftwoodX, driftwoodY, 1, false);
  }
  if (rank >= 7) {
    fishart::drawOutlinedPackedSprite(renderer, fishart::kDragonStone, tankX + 24,
                                      sandTop - fishart::kDragonStone.height + 3, 1, false);
  }
  if (rank >= 8) {
    fishart::drawOutlinedPackedSprite(renderer, fishart::kSlateCave, tankX + tankW * 38 / 100,
                                      sandTop - fishart::kSlateCave.height + 3, 1, false);
  }

  // Staggered 2-frame plant sway phases so plants undulate organically.
  const int swayA = animFrame & 1;
  const int swayB = (animFrame + 1) & 1;

  // Base plants (Rank 1+): Vallisneria, Rotala, and Java Moss cushions.
  const auto& val = fishart::kPlantVallisneria[swayA];
  fishart::drawOutlinedPackedSprite(renderer, val, tankX + 10, sandTop - val.height + 3, 1, false);

  const auto& rotLeft = fishart::kPlantRotala[swayB];
  fishart::drawOutlinedPackedSprite(renderer, rotLeft, tankX + 82, sandTop - rotLeft.height + 2, 1, false);

  const auto& rotRight = fishart::kPlantRotala[swayA];
  fishart::drawOutlinedPackedSprite(renderer, rotRight, tankX + tankW - 126, sandTop - rotRight.height + 2, 1, false);

  fishart::drawOutlinedPackedSprite(renderer, fishart::kPlantJavaMoss, tankX + 126,
                                    sandTop - fishart::kPlantJavaMoss.height + 3, 1, false);
  fishart::drawOutlinedPackedSprite(renderer, fishart::kPlantJavaMoss, tankX + tankW - 92,
                                    sandTop - fishart::kPlantJavaMoss.height + 3, 1, true);

  // Rank-unlocked plants layered over hardscape:
  // Anubias (2), Amazon Sword (3), Java Fern on driftwood (4), Hornwort (6),
  // and Cryptocoryne (7).
  if (rank >= 2) {
    fishart::drawOutlinedPackedSprite(renderer, fishart::kPlantAnubias, tankX + tankW * 24 / 100,
                                      sandTop - fishart::kPlantAnubias.height + 2, 1, false);
  }
  if (rank >= 3) {
    const auto& sword = fishart::kPlantAmazonSword[swayA];
    fishart::drawOutlinedPackedSprite(renderer, sword, tankX + tankW * 43 / 100, sandTop - sword.height + 2, 1, false);
  }
  if (rank >= 4) {
    const auto& fern = fishart::kPlantJavaFern[swayB];
    fishart::drawOutlinedPackedSprite(renderer, fern, driftwoodX + 46,
                                      sandTop - fishart::kDriftwoodArch.height + 20 - fern.height / 2, 1, false);
  }
  if (rank >= 6) {
    const auto& hornL = fishart::kPlantHornwort[swayA];
    const auto& hornR = fishart::kPlantHornwort[swayB];
    fishart::drawOutlinedPackedSprite(renderer, hornL, tankX + tankW * 27 / 100, waterTop + 1, 1, false);
    fishart::drawOutlinedPackedSprite(renderer, hornR, tankX + tankW * 64 / 100, waterTop + 1, 1, false);
  }
  if (rank >= 7) {
    fishart::drawOutlinedPackedSprite(renderer, fishart::kPlantCrypt, tankX + tankW * 43 / 100,
                                      sandTop - fishart::kPlantCrypt.height + 2, 1, false);
  }

  // Plant pearling: tiny oxygen micro-bubbles rising from healthy plants when
  // the tank light is ON and algae is low.
  if (lightOn && pet.algae < 30) {
    const int pearlXs[3] = {
        tankX + 46,
        tankX + tankW * 43 / 100 + 38,
        tankX + tankW * 43 / 100 + 68,
    };
    const int pearlCount = (rank >= 3) ? 3 : 1;
    for (int i = 0; i < pearlCount; ++i) {
      const int lift = ((animFrame * 13 + i * 29) % 88) + 26;
      const int bx = pearlXs[i] + (((animFrame + i) & 1) ? 2 : -2);
      const int by = std::max(waterTop + 12, sandTop - 78 - lift);
      drawOutlinedBubble(renderer, bx, by, (i == 1) ? 5 : 4);
    }
  }

  // Decor milestones: Castle at Rank 2, Treasure Chest at Rank 3, and both
  // at Rank 4+.
  const bool castleVisible = (rank == 2) || (rank >= 4);
  const bool chestVisible = (rank >= 3);
  const int castleX = tankX + tankW - fishart::kCastle.width - 14;
  if (castleVisible) {
    fishart::drawOutlinedPackedSprite(renderer, fishart::kCastle, castleX, sandTop - fishart::kCastle.height + 4, 1,
                                      false);
  }
  if (chestVisible) {
    const int chestX = castleX - fishart::kChest.width - 28;
    const bool nearChest = (std::abs(mainFishX - chestX) < 60) && (mainFishY > sandTop - 100);
    const fishart::OutlinedPackedSprite& chest = nearChest ? fishart::kChestOpen : fishart::kChest;
    const int chestY = sandTop - chest.height + 2;
    fishart::drawOutlinedPackedSprite(renderer, chest, chestX, chestY, 1, false);
    if (nearChest) {
      // Rising treasure bubbles when the fish opens the chest.
      for (int b = 0; b < 3; ++b) {
        const int lift = ((animFrame * 14 + b * 19) % 44) + 6;
        const int bx = chestX + 12 + b * 7 + (((animFrame + b) & 1) ? 2 : -2);
        const int by = std::max(waterTop + 10, chestY - lift);
        drawOutlinedBubble(renderer, bx, by, (b == 1) ? 7 : 5);
      }
    }
  }

  // Dwarf Hairgrass foreground tufts along the sand.
  if (rank >= 5) {
    const int hgY = sandTop - fishart::kPlantHairgrass.height + 2;
    fishart::drawOutlinedPackedSprite(renderer, fishart::kPlantHairgrass, tankX + tankW * 31 / 100, hgY, 1, false);
    fishart::drawOutlinedPackedSprite(renderer, fishart::kPlantHairgrass, tankX + tankW * 49 / 100, hgY, 1, true);
    fishart::drawOutlinedPackedSprite(renderer, fishart::kPlantHairgrass, tankX + tankW * 63 / 100, hgY, 1, false);
  }

  // Algae crew (shrimp and snail). The snail climbs the castle wall when near it.
  const fishart::OutlinedPackedSprite& shrimp = fishart::kShrimp[animFrame & 1];
  fishart::drawOutlinedPackedSprite(renderer, shrimp, crew.shrimpX, sandTop - shrimp.height + 2, 1, crew.shrimpVx < 0);
  const fishart::OutlinedPackedSprite& snail = fishart::kSnail[animFrame & 1];
  const int castleBase = castleX - snail.width;
  const int snailY = (castleVisible && crew.snailX > castleBase)
                         ? (sandTop - snail.height - 16 - ((animFrame & 2) ? 8 : 0))
                         : (sandTop - snail.height + 2);
  fishart::drawOutlinedPackedSprite(renderer, snail, crew.snailX, snailY, 1, crew.snailVx < 0);

  // Waste spots.
  for (int w = 0; w < pet.waste; ++w) {
    fishart::drawOutlinedPackedSprite(renderer, fishart::kPoop, tankX + 135 + w * 48,
                                      sandTop - fishart::kPoop.height + 2, 1, false);
  }

  // Badge rare plants & decor (honors Rare Loadout & Aquascape Presets).
  if (isRareVisible(pet, RareAmphora)) {
    const int ax = tankX + tankW * 13 / 100;
    const int ay = sandTop - fishart::kRareAmphora.height + 2;
    fishart::drawOutlinedPackedSprite(renderer, fishart::kRareAmphora, ax, ay, 1, false);
    const int lift = ((animFrame * 14) % 42) + 8;
    drawOutlinedBubble(renderer, ax + fishart::kRareAmphora.width - 4 + ((animFrame & 1) ? 2 : -2),
                       std::max(waterTop + 12, ay - lift), 5);
  }
  if (isRareVisible(pet, RareMarimo)) {
    const int mx = tankX + tankW * 55 / 100 + ((animFrame & 3) == 1 ? 1 : ((animFrame & 3) == 3 ? -1 : 0));
    const int my = sandTop - fishart::kRareMarimo.height + 2;
    fishart::drawOutlinedPackedSprite(renderer, fishart::kRareMarimo, mx, my, 1, false);
    if (lightOn && pet.algae < 30) {
      const int lift = ((animFrame * 11) % 36) + 8;
      drawOutlinedBubble(renderer, mx + fishart::kRareMarimo.width / 2 + ((animFrame & 1) ? 1 : -1),
                         std::max(waterTop + 14, my - lift), 4);
    }
  }
  if (isRareVisible(pet, RareLotus)) {
    const int lx = tankX + tankW * 47 / 100;
    const int ly = waterTop - 12 + ((animFrame & 1) ? 1 : -1);
    fishart::drawOutlinedPackedSprite(renderer, fishart::kRareLotus, lx, ly, 1, false);
  }
}

void drawTankFish(GfxRenderer& renderer, const PetState& pet, uint8_t species, int x, int y, int vx, int frame,
                  bool puffed) {
  const uint8_t growth = (pet.growth < GrowthCount) ? pet.growth : Egg;
  if (growth == Egg) {
    // Gentle nestle wiggle on the sand without changing vertical resting line.
    const int wiggle = (frame & 1) ? 1 : -1;
    fishart::drawStageSprite(renderer, species, growth, static_cast<uint8_t>(frame & 1), x + wiggle, y, 1, false);
    return;
  }
  // 4-phase sinusoidal swim bob, staggered by species so fish don't bob in lockstep.
  static constexpr int kSwimBob[4] = {-2, 0, 2, 0};
  const int bob = kSwimBob[(frame + species) & 3];
  const uint8_t animFr = static_cast<uint8_t>(frame & 1);
  if (puffed && species == Pufferfish) {
    fishart::drawPufferPuffedSprite(renderer, growth, animFr, x, y + bob, 1, vx < 0);
    return;
  }
  fishart::drawStageSprite(renderer, species, growth, animFr, x, y + bob, 1, vx < 0);
}

void drawTankFishGroup(GfxRenderer& renderer, const PetState& pet, uint8_t species, uint8_t count, GroupKind kind,
                       int leaderX, int leaderY, int vx, int frame, const AquariumLayout& layout, bool pufferPuffed) {
  if (count == 0) return;
  const uint8_t growth = (pet.growth < GrowthCount) ? pet.growth : Egg;
  const int spriteW = fishart::stageDisplayWidth(species, growth);
  const int spriteH = fishart::stageDisplayHeight(species, growth);
  const int maxX = std::max(layout.tankX + 6, layout.tankX + layout.tankW - 6 - spriteW);
  const int maxY = std::max(layout.waterTop + 4, layout.sandTop - 2 - spriteH);
  const bool facingLeft = vx < 0;
  const bool puffedHere = pufferPuffed && (species == Pufferfish);
  const int draws = std::max(1, static_cast<int>(count));
  static constexpr int kDriftX[4] = {-2, 0, 2, 0};
  static constexpr int kDriftY[4] = {0, 2, 0, -2};
  for (int member = draws - 1; member >= 0; --member) {
    int dx = 0;
    int dy = 0;
    groupFormationOffset(kind, static_cast<uint8_t>(member), facingLeft, dx, dy);
    if (member > 0) {
      dx += kDriftX[(frame + member * 2) & 3];
      dy += kDriftY[(frame + member) & 3];
    }
    int mx = std::max(layout.tankX + 6, std::min(maxX, leaderX + dx));
    int my = std::max(layout.waterTop + 4, std::min(maxY, leaderY + dy));
    if (puffedHere && growth > Egg) {
      const fishart::StageSprite& puffed =
          fishart::pufferPuffedSprite(growth, static_cast<uint8_t>((frame + member) & 1));
      const int extraX = std::max(0, (static_cast<int>(puffed.width) - spriteW) / 2);
      const int extraY = std::max(0, (static_cast<int>(puffed.height) - spriteH) / 2);
      mx = std::max(layout.tankX + 7 + extraX, std::min(maxX - extraX, mx));
      my = std::max(layout.waterTop + 5 + extraY, std::min(maxY - extraY, my));
    }
    drawTankFish(renderer, pet, species, mx, my, vx, frame + member, puffedHere);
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
