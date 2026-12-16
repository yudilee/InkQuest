#pragma once

#include <GfxRenderer.h>

#include <cstdint>

#include "FishPetLayout.h"
#include "FishPetState.h"

namespace fishpet {

// Shared, layout-driven rendering for the live aquarium and the sleep screen.
struct AquariumCrew {
  int shrimpX = 0;
  int shrimpVx = 5;
  int snailX = 0;
  int snailVx = 2;
};

void drawAquariumEnvironment(GfxRenderer& renderer, const AquariumLayout& layout, const PetState& pet, uint8_t rank,
                             int animFrame, bool lightOn, const AquariumCrew& crew, int mainFishX, int mainFishY);

void drawTankFish(GfxRenderer& renderer, const PetState& pet, uint8_t species, int x, int y, int vx, int frame);

void drawTankFooter(GfxRenderer& renderer, const AquariumLayout& layout, const char* text);

void drawGrowthPips(GfxRenderer& renderer, int x, int y, uint8_t growth);

}  // namespace fishpet
