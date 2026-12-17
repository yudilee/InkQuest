#pragma once

#include <GfxRenderer.h>

#include <cstdint>

#include "FishPetCommunity.h"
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

void drawTankFish(GfxRenderer& renderer, const PetState& pet, uint8_t species, int x, int y, int vx, int frame,
                  bool puffed = false);

// Draw a singleton/school at its leader position. Followers use the group
// formation behind the leader so a school moves as one tight unit.
void drawTankFishGroup(GfxRenderer& renderer, const PetState& pet, uint8_t species, uint8_t count, GroupKind kind,
                       int leaderX, int leaderY, int vx, int frame, const AquariumLayout& layout,
                       bool pufferPuffed = false);

void drawTankFooter(GfxRenderer& renderer, const AquariumLayout& layout, const char* text);

void drawGrowthPips(GfxRenderer& renderer, int x, int y, uint8_t growth);

}  // namespace fishpet
