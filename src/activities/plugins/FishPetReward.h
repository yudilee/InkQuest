#pragma once

#include <cstdint>

#include "FishPetState.h"

class GfxRenderer;

namespace fishpet {

constexpr char kSavePath[] = "/.crosspoint/fishpet.dat";

// FSH3 read/write with in-place FSH2 migration. A returned state may have
// species == SpeciesUnset (old Egg/Fry save), which asks the tank to show the
// one-time species chooser.
bool loadPetStateFromFile(PetState& state, bool* migrated = nullptr);
bool savePetStateToFile(const PetState& state);
bool deletePetStateFile();
// Award reading-milestone eggs using completed books from aggregated reading
// stats. Returns the number of new eggs added (may be 0).
uint8_t collectReadingEggs(PetState& state, uint32_t* completedBooks = nullptr);
// Evaluate the 11 reading badges against aggregated stats and award one
// Special Blind-Box Egg per newly unlocked badge.
ReadingStatsSnapshot loadReadingStatsSnapshot();
uint8_t collectReadingBadges(PetState& state, uint16_t* outNewMask = nullptr, ReadingStatsSnapshot* outStats = nullptr);
// Clear eggs/bonus tankmates and establish a baseline at the current completed
// book count (used by Start Fresh).
void resetReadingEggs(PetState& state);

// Reader reward: elapsed decay first, then +2 care (and a small mood nudge).
void awardCare(uint32_t points);

// Sleep-screen mode comes from the persisted Fish Tank state.
uint32_t sleepRefreshMinutes();
bool isSleepScreenEnabled();
uint8_t renderSleepScreen(GfxRenderer& renderer);

}  // namespace fishpet
