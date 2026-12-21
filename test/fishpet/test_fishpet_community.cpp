#include <cstdio>
#include <cstring>

#include "FishPetCommunity.h"
#include "FishPetState.h"

using namespace fishpet;

static int failures = 0;

#define CHECK(cond)                                                        \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                          \
    }                                                                      \
  } while (0)

static PetState petAt(uint32_t care, uint8_t species = Goldfish) {
  PetState state;
  state.species = species;
  state.carePoints = care;
  state.growth = growthFor(care, 0);
  return state;
}

static void testProfiles() {
  CHECK(speciesProfile(Guppy).unlockRank == 2);
  CHECK(speciesProfile(NeonTetra).unlockRank == 6);
  CHECK(speciesProfile(NeonTetra).kind == GroupKind::School);
  CHECK(speciesProfile(NeonTetra).groupCount == 3);
  CHECK(speciesProfile(Corydoras).unlockRank == 7);
  CHECK(speciesProfile(Corydoras).kind == GroupKind::BottomGrazer);
  CHECK(speciesProfile(Corydoras).groupCount == 2);
  CHECK(isSchoolingSpecies(NeonTetra));
  CHECK(!isSchoolingSpecies(Guppy));
  CHECK(isBottomGrazer(Corydoras));
  CHECK(speciesProfile(Betta).unlockRank == 8);
  for (uint8_t species = 0; species < SpeciesCount; ++species) {
    const SpeciesProfile& profile = speciesProfile(species);
    CHECK(profile.name != nullptr && profile.name[0] != '\0');
    CHECK(profile.minDepthPct <= profile.maxDepthPct);
    CHECK(profile.maxDepthPct <= 100);
    CHECK(profile.speed > 0);
  }
}

static void testRosterProgression() {
  const uint32_t careForRank[9] = {0, 0, 25, 65, 120, 200, 240, 320, 420};
  const uint8_t expectedCounts[9] = {0, 0, 1, 2, 3, 4, 5, 6, 7};
  for (uint8_t rank = 1; rank <= 8; ++rank) {
    const PetState pet = petAt(careForRank[rank]);
    CHECK(rankForCare(pet.carePoints) == rank);
    const Roster roster = buildRoster(pet);
    CHECK(roster.count == expectedCounts[rank]);
    for (uint8_t i = 0; i < roster.count; ++i) {
      CHECK(roster.groups[i].species != SpeciesUnset);
      CHECK(roster.groups[i].count >= 1);
      CHECK(roster.groups[i].unlockRank <= rank);
    }
    if (rank >= 6) {
      bool foundNeon = false;
      for (uint8_t i = 0; i < roster.count; ++i) {
        if (roster.groups[i].species == NeonTetra) foundNeon = true;
        if (rank < 8) CHECK(roster.groups[i].species != Betta);  // main is Goldfish; Betta arrives at rank 8
      }
      CHECK(foundNeon);
    }
    if (rank >= 7) {
      bool found = false;
      for (uint8_t i = 0; i < roster.count; ++i) {
        if (roster.groups[i].species == Corydoras) found = true;
      }
      CHECK(found);
    }
    if (rank == 8) {
      CHECK(roster.groups[roster.count - 1].species == Betta);
      CHECK(roster.groups[roster.count - 1].count == 1);
    }
    CHECK(countBettas(pet, roster) == ((rank == 8) ? 1 : 0));
  }
  CHECK(buildRoster(petAt(65)).groups[1].species == Molly);
  CHECK(buildRoster(petAt(320)).groups[5].species == Corydoras);
}

static void testBettaInvariant() {
  const PetState mainBetta = petAt(420, Betta);
  const Roster roster = buildRoster(mainBetta);
  CHECK(roster.count == 6);
  for (uint8_t i = 0; i < roster.count; ++i) CHECK(roster.groups[i].species != Betta);
  CHECK(countBettas(mainBetta, roster) == 1);

  const PetState communityWithBetta = petAt(420, Goldfish);
  const Roster communityRoster = buildRoster(communityWithBetta);
  CHECK(communityRoster.count == 7);
  CHECK(countBettas(communityWithBetta, communityRoster) == 1);
  for (uint8_t i = 0; i < communityRoster.count; ++i) {
    CHECK(communityRoster.groups[i].species != Betta || communityRoster.groups[i].count == 1);
  }
}

static void testBonusTankmates() {
  PetState rank1 = petAt(0);
  CHECK(chooseEggTankmate(rank1, 0) == SpeciesUnset);

  PetState rank2 = petAt(25);
  CHECK(chooseEggTankmate(rank2, 0) == Guppy);
  rank2.bonusTankmates = static_cast<uint8_t>(1u << Guppy);
  CHECK(chooseEggTankmate(rank2, 0) == SpeciesUnset);
  CHECK(buildRoster(rank2).groups[0].count == 2);

  PetState rank8 = petAt(420);
  CHECK(chooseEggTankmate(rank8, 0) == Guppy);
  CHECK(chooseEggTankmate(rank8, 1) == Molly);
  CHECK(chooseEggTankmate(rank8, 2) == Pufferfish);
  CHECK(chooseEggTankmate(rank8, 3) == Catfish);
  CHECK(chooseEggTankmate(rank8, 4) == NeonTetra);
  CHECK(chooseEggTankmate(rank8, 5) == Corydoras);
  CHECK(chooseEggTankmate(rank8, 6) == Guppy);
  rank8.bonusTankmates = static_cast<uint8_t>((1u << Guppy) | (1u << NeonTetra) | (1u << Corydoras) | (1u << Betta));
  const Roster bonusRoster = buildRoster(rank8);
  CHECK(bonusRoster.count == 7);
  CHECK(bonusRoster.groups[0].species == Guppy && bonusRoster.groups[0].count == 2);
  CHECK(bonusRoster.groups[4].species == NeonTetra && bonusRoster.groups[4].count == 4);
  CHECK(bonusRoster.groups[5].species == Corydoras && bonusRoster.groups[5].count == 3);
  CHECK(countBettas(rank8, bonusRoster) == 1);
  uint8_t remaining = 0;
  for (uint8_t i = 0; i < SpeciesCount; ++i) {
    const uint8_t species = chooseEggTankmate(rank8, static_cast<uint32_t>(i));
    if (species == Guppy || species == NeonTetra || species == Corydoras) continue;
    if (species != SpeciesUnset) ++remaining;
  }
  CHECK(remaining > 0);
  CHECK(chooseEggTankmate(rank8, 0) == Molly);
  rank8.bonusTankmates = kEggEligibleTankmateMask;
  CHECK(chooseEggTankmate(rank8, 0) == SpeciesUnset);
}

static void testLabels() {
  CHECK(std::strcmp(rankUnlockLabel(2, false), "Guppy") == 0);
  CHECK(std::strcmp(rankUnlockLabel(6, false), "Neon Tetra school") == 0);
  CHECK(std::strcmp(rankUnlockLabel(7, false), "Corydoras school") == 0);
  CHECK(std::strcmp(rankUnlockLabel(8, false), "Betta") == 0);
  CHECK(std::strcmp(rankUnlockLabel(8, true), "Slate Cave") == 0);
  CHECK(std::strcmp(nextRankUnlockLabel(5, false), "Neon Tetra") == 0);
  CHECK(std::strcmp(nextRankUnlockLabel(6, false), "Corydoras") == 0);
  CHECK(std::strcmp(nextRankUnlockLabel(7, true), "Slate Cave") == 0);
  CHECK(std::strcmp(nextRankUnlockLabel(7, false), "Betta") == 0);
  CHECK(std::strcmp(nextRankUnlockLabel(8, false), "") == 0);
}

static void testCoryCycle() {
  CHECK(coryPhaseAt(0) == CoryPhase::Bottom);
  CHECK(coryPhaseAt(7999) == CoryPhase::Bottom);
  CHECK(coryPhaseAt(8000) == CoryPhase::Ascending);
  CHECK(coryPhaseAt(11999) == CoryPhase::Ascending);
  CHECK(coryPhaseAt(12000) == CoryPhase::Surface);
  CHECK(coryPhaseAt(17999) == CoryPhase::Surface);
  CHECK(coryPhaseAt(18000) == CoryPhase::Descending);
  CHECK(coryPhaseAt(21999) == CoryPhase::Descending);
  CHECK(coryPhaseAt(22000) == CoryPhase::Bottom);
  CHECK(coryPhaseAt(68000) == CoryPhase::Ascending);  // repeats each minute
  CHECK(coryDepthPercent(0) == 100);
  CHECK(coryDepthPercent(7999) == 100);
  CHECK(coryDepthPercent(9000) == 75);
  CHECK(coryDepthPercent(10000) == 50);
  CHECK(coryDepthPercent(11000) == 25);
  CHECK(coryDepthPercent(12000) == 0);
  CHECK(coryDepthPercent(17000) == 0);
  CHECK(coryDepthPercent(20000) == 50);
  CHECK(coryDepthPercent(21000) == 75);
  CHECK(coryDepthPercent(22000) == 100);
  CHECK(coryDepthPercent(60000) == 100);
}

static void testFormations() {
  CHECK(groupHorizontalPadding(GroupKind::Single) == 0);
  CHECK(groupHorizontalPadding(GroupKind::School) == 31);
  CHECK(groupHorizontalPadding(GroupKind::BottomGrazer) == 40);
  int dx = 99;
  int dy = 99;
  groupFormationOffset(GroupKind::School, 0, false, dx, dy);
  CHECK(dx == 0 && dy == 0);
  groupFormationOffset(GroupKind::School, 1, false, dx, dy);
  CHECK(dx == -31 && dy == 16);
  groupFormationOffset(GroupKind::School, 1, true, dx, dy);
  CHECK(dx == 31 && dy == 16);
  groupFormationOffset(GroupKind::School, 2, false, dx, dy);
  CHECK(dx == -27 && dy == -16);
  groupFormationOffset(GroupKind::BottomGrazer, 1, false, dx, dy);
  CHECK(dx == -40 && dy == 5);
  groupFormationOffset(GroupKind::BottomGrazer, 1, true, dx, dy);
  CHECK(dx == 40 && dy == 5);
  groupFormationOffset(GroupKind::School, 3, false, dx, dy);
  CHECK(dx == -8 && dy == 32);
  groupFormationOffset(GroupKind::BottomGrazer, 2, false, dx, dy);
  CHECK(dx == -22 && dy == -6);
  groupFormationOffset(GroupKind::Single, 1, false, dx, dy);
  CHECK(dx == -28 && dy == 8);
  groupFormationOffset(GroupKind::Single, 1, true, dx, dy);
  CHECK(dx == 28 && dy == 8);
}

int main() {
  testProfiles();
  testRosterProgression();
  testBettaInvariant();
  testBonusTankmates();
  testLabels();
  testCoryCycle();
  testFormations();
  if (failures != 0) {
    std::fprintf(stderr, "%d Fish Tank community test(s) failed\n", failures);
    return 1;
  }
  std::printf("Fish Tank community tests passed\n");
  return 0;
}
