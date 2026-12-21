#include "FishPetCommunity.h"

#include <algorithm>

namespace fishpet {

namespace {

// Keep this table ordered by species enum. Depth percentages describe the
// leader's vertical travel band; 0 is the water surface and 100 is the sand.
const SpeciesProfile kProfiles[SpeciesCount] = {
    {"Goldfish", 0, 35, 75, 6, GroupKind::Single, 0},    {"Guppy", 2, 15, 55, 9, GroupKind::Single, 1},
    {"Betta", 8, 20, 65, 7, GroupKind::Single, 1},       {"Molly", 3, 40, 80, 7, GroupKind::Single, 1},
    {"Pufferfish", 4, 45, 85, 5, GroupKind::Single, 1},  {"Catfish", 5, 80, 100, 4, GroupKind::Single, 1},
    {"Neon Tetra", 6, 15, 50, 11, GroupKind::School, 3}, {"Corydoras", 7, 85, 100, 6, GroupKind::BottomGrazer, 2},
};

constexpr uint32_t kCoryBottomUntilMs = 8000;
constexpr uint32_t kCoryAscendUntilMs = 12000;
constexpr uint32_t kCorySurfaceUntilMs = 18000;
constexpr uint32_t kCoryDescendUntilMs = 22000;

uint8_t lerpPercent(uint8_t from, uint8_t to, uint32_t elapsed, uint32_t duration) {
  if (duration == 0) return to;
  const int fromInt = from;
  const int toInt = to;
  const int value =
      fromInt + ((toInt - fromInt) * static_cast<int>(std::min(elapsed, duration))) / static_cast<int>(duration);
  return static_cast<uint8_t>(std::max(0, std::min(100, value)));
}

}  // namespace

const SpeciesProfile& speciesProfile(uint8_t species) { return kProfiles[(species < SpeciesCount) ? species : 0]; }

bool isSchoolingSpecies(uint8_t species) { return speciesProfile(species).kind == GroupKind::School; }

bool isBottomGrazer(uint8_t species) { return speciesProfile(species).kind == GroupKind::BottomGrazer; }

Roster buildRoster(const PetState& pet) {
  Roster roster;
  const uint8_t rank = rankForCare(pet.carePoints);
  const bool mainIsBetta = pet.species == Betta;
  for (uint8_t unlockRank = 2; unlockRank <= kMaxTankRank; ++unlockRank) {
    if (unlockRank > rank) break;
    for (uint8_t species = 0; species < SpeciesCount; ++species) {
      const SpeciesProfile& profile = kProfiles[species];
      if (profile.unlockRank != unlockRank) continue;
      if (species == Betta && mainIsBetta) continue;
      if (roster.count >= kMaxGroups) return roster;
      RosterGroup& group = roster.groups[roster.count++];
      group.species = species;
      group.count = profile.groupCount;
      if (species != Betta && hasBonusTankmate(pet, species)) ++group.count;
      group.unlockRank = profile.unlockRank;
      group.kind = profile.kind;
    }
  }
  return roster;
}

uint8_t chooseEggTankmate(const PetState& pet, uint32_t roll) {
  const Roster roster = buildRoster(pet);
  uint8_t eligible[SpeciesCount];
  uint8_t count = 0;
  for (uint8_t i = 0; i < roster.count; ++i) {
    const uint8_t species = roster.groups[i].species;
    if (species == Betta || hasBonusTankmate(pet, species)) continue;
    eligible[count++] = species;
  }
  if (count == 0) return SpeciesUnset;
  return eligible[roll % count];
}

uint8_t countBettas(const PetState& pet, const Roster& roster) {
  uint8_t count = (pet.species == Betta) ? 1 : 0;
  for (uint8_t i = 0; i < roster.count; ++i) {
    if (roster.groups[i].species == Betta) ++count;
  }
  return count;
}

const char* rankUnlockLabel(uint8_t rank, bool mainIsBetta) {
  switch (rank) {
    case 2:
      return "Guppy";
    case 3:
      return "Molly";
    case 4:
      return "Pufferfish";
    case 5:
      return "Catfish";
    case 6:
      return "Neon Tetra school";
    case 7:
      return "Corydoras school";
    case 8:
      return mainIsBetta ? "Slate Cave" : "Betta";
    default:
      return "";
  }
}

const char* nextRankUnlockLabel(uint8_t rank, bool mainIsBetta) {
  if (rank >= kMaxTankRank) return "";
  switch (rank + 1) {
    case 6:
      return "Neon Tetra";
    case 7:
      return "Corydoras";
    case 8:
      return mainIsBetta ? "Slate Cave" : "Betta";
    default:
      return rankUnlockLabel(static_cast<uint8_t>(rank + 1), mainIsBetta);
  }
}

CoryPhase coryPhaseAt(uint32_t cycleElapsedMs) {
  const uint32_t p = cycleElapsedMs % kCoryCycleMs;
  if (p < kCoryBottomUntilMs) return CoryPhase::Bottom;
  if (p < kCoryAscendUntilMs) return CoryPhase::Ascending;
  if (p < kCorySurfaceUntilMs) return CoryPhase::Surface;
  if (p < kCoryDescendUntilMs) return CoryPhase::Descending;
  return CoryPhase::Bottom;
}

uint8_t groupHorizontalPadding(GroupKind kind) {
  switch (kind) {
    case GroupKind::School:
      return 31;
    case GroupKind::BottomGrazer:
      return 40;
    default:
      return 0;
  }
}

void groupFormationOffset(GroupKind kind, uint8_t member, bool facingLeft, int& dx, int& dy) {
  dx = 0;
  dy = 0;
  if (member == 0) return;
  int storedDx = 0;
  int storedDy = 0;
  if (kind == GroupKind::School) {
    static constexpr int kSchoolDx[4] = {0, -31, -27, -8};
    static constexpr int kSchoolDy[4] = {0, 16, -16, 32};
    const uint8_t index = (member < 4) ? member : 3;
    storedDx = kSchoolDx[index];
    storedDy = kSchoolDy[index];
  } else if (kind == GroupKind::BottomGrazer) {
    static constexpr int kBottomDx[3] = {0, -40, -22};
    static constexpr int kBottomDy[3] = {0, 5, -6};
    const uint8_t index = (member < 3) ? member : 2;
    storedDx = kBottomDx[index];
    storedDy = kBottomDy[index];
  } else {
    // A single-species reading-egg bonus adds a second fish in tandem.
    storedDx = -28;
    storedDy = 8;
  }
  dx = facingLeft ? -storedDx : storedDx;
  dy = storedDy;
}

uint8_t coryDepthPercent(uint32_t cycleElapsedMs) {
  const uint32_t p = cycleElapsedMs % kCoryCycleMs;
  if (p < kCoryBottomUntilMs) return 100;
  if (p < kCoryAscendUntilMs) {
    return lerpPercent(100, 0, p - kCoryBottomUntilMs, kCoryAscendUntilMs - kCoryBottomUntilMs);
  }
  if (p < kCorySurfaceUntilMs) return 0;
  if (p < kCoryDescendUntilMs) {
    return lerpPercent(0, 100, p - kCorySurfaceUntilMs, kCoryDescendUntilMs - kCorySurfaceUntilMs);
  }
  return 100;
}

}  // namespace fishpet
