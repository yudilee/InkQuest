#pragma once

#include <cstdint>

#include "FishPetState.h"

namespace fishpet {

// How a tankmate species lives in the tank. Tankmates are still independent
// fixed-species groups: a school is a formation of the same species, not one
// fish changing into another.
enum class GroupKind : uint8_t {
  Single = 0,
  School = 1,        // open-water schooling fish (Neon Tetra)
  BottomGrazer = 2,  // bottom-schooling fish with periodic surface trips (Corydoras)
};

struct SpeciesProfile {
  const char* name;
  uint8_t unlockRank;   // 0 = starter-only profile, not added as a tankmate group
  uint8_t minDepthPct;  // 0 = just under the surface, 100 = just above the sand
  uint8_t maxDepthPct;
  uint8_t speed;  // pixels per animation step
  GroupKind kind;
  uint8_t groupCount;
};

// Tank groups are built from care rank. The Betta group is skipped when the
// main fish is already a Betta, which enforces the one-Betta invariant.
constexpr uint8_t kMaxGroups = 8;

struct RosterGroup {
  uint8_t species = SpeciesUnset;
  uint8_t count = 0;
  uint8_t unlockRank = 0;
  GroupKind kind = GroupKind::Single;
};

struct Roster {
  RosterGroup groups[kMaxGroups];
  uint8_t count = 0;
};

const SpeciesProfile& speciesProfile(uint8_t species);
bool isSchoolingSpecies(uint8_t species);
bool isBottomGrazer(uint8_t species);
Roster buildRoster(const PetState& pet);
// Chooses an already-unlocked, non-Betta tankmate that does not yet have its
// one reading-egg bonus individual. Returns SpeciesUnset if none is eligible.
uint8_t chooseEggTankmate(const PetState& pet, uint32_t roll);
uint8_t countBettas(const PetState& pet, const Roster& roster);
const char* rankUnlockLabel(uint8_t rank, bool mainIsBetta);
const char* nextRankUnlockLabel(uint8_t rank, bool mainIsBetta);

// Corydoras surface cycle. Starting at group creation, the group spends the
// first 8 s on the sand, rises for 4 s, stays at the surface for 6 s, descends
// for 4 s, then repeats the surface trip once per minute. Percentages are
// 0 = surface to 100 = bottom.
constexpr uint32_t kCoryCycleMs = 60000;
enum class CoryPhase : uint8_t { Bottom = 0, Ascending = 1, Surface = 2, Descending = 3 };
CoryPhase coryPhaseAt(uint32_t cycleElapsedMs);
uint8_t coryDepthPercent(uint32_t cycleElapsedMs);

// Formation offsets for school groups. The member at index 0 is the leader.
// Followers trail behind the leader's facing direction, so the same offsets
// work for left- and right-facing schools.
uint8_t groupHorizontalPadding(GroupKind kind);
void groupFormationOffset(GroupKind kind, uint8_t member, bool facingLeft, int& dx, int& dy);

}  // namespace fishpet
