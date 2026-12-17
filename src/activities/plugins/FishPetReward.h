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

// Reader reward: elapsed decay first, then +2 care (and a small mood nudge).
void awardCare(uint32_t points);

// Sleep-screen mode comes from the persisted Fish Tank state.
uint32_t sleepRefreshMinutes();
bool isSleepScreenEnabled();
uint8_t renderSleepScreen(GfxRenderer& renderer);

}  // namespace fishpet
