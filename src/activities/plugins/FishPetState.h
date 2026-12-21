#pragma once

#include <cstddef>
#include <cstdint>

namespace fishpet {

constexpr uint64_t kValidEpochSec = 1700000000ULL;
constexpr uint32_t kOfflineCapMinutes = 7U * 24U * 60U;
constexpr uint32_t kToolCooldownSec = 30UL * 60UL;
constexpr uint8_t kDailyToolXpCap = 8;
constexpr uint8_t kToolXpToolCount = 5;  // Feed, Clean, Filter, Medicine, Play
constexpr uint8_t kStarterSpeciesCount = 4;
constexpr uint8_t kMaxTankRank = 8;

enum Species : uint8_t {
  Goldfish = 0,
  Guppy = 1,
  Betta = 2,
  Molly = 3,
  Pufferfish = 4,
  Catfish = 5,
  NeonTetra = 6,
  Corydoras = 7,
  SpeciesCount = 8,
  SpeciesUnset = 0xFF,
};

// Reading Mystery Eggs: one egg per N finished books. The first reading-egg
// check backfills a small capped reward for books already finished before the
// feature existed; Start Fresh establishes a fresh baseline.
constexpr uint8_t kBooksPerMysteryEgg = 3;
constexpr uint8_t kInitialMysteryEggBackfillCap = 3;
constexpr uint8_t kMaxPendingMysteryEggs = 9;
constexpr uint8_t kMysteryEggTreatCare = 5;
constexpr uint8_t kEggFlagInitialized = 0x01;
// Eligible bonus tankmate species (Betta is excluded by the one-Betta rule).
constexpr uint8_t kEggEligibleTankmateMask =
    (1u << Guppy) | (1u << Molly) | (1u << Pufferfish) | (1u << Catfish) | (1u << NeonTetra) | (1u << Corydoras);

enum Growth : uint8_t {
  Egg = 0,
  Fry = 1,
  Juvenile = 2,
  Adult = 3,
  Elder = 4,
  GrowthCount = 5,
};

enum Tool : uint8_t {
  Feed = 0,
  Clean = 1,
  Filter = 2,
  Medicine = 3,
  Play = 4,
  Light = 5,
  Sleep = 6,
  Eggs = 7,
  Fresh = 8,
  ToolCount = 9,
};

enum SleepMode : uint8_t {
  SleepOff = 0,
  SleepStatic = 1,
  Sleep30m = 2,
  Sleep60m = 3,
  SleepModeCount = 4,
};

struct PetState {
  uint8_t species = SpeciesUnset;
  uint8_t growth = Egg;
  uint8_t seenGrowth = Egg;
  uint8_t seenRank = 1;
  uint8_t hunger = 80;
  uint8_t algae = 12;
  uint8_t happy = 85;
  uint8_t sick = 0;
  uint8_t waste = 0;
  uint8_t sleepMode = SleepOff;
  uint8_t feedTally = 0;
  uint8_t toolXpToday = 0;
  uint8_t eggCount = 0;
  uint8_t bonusTankmates = 0;  // one bonus individual per species bit
  uint8_t eggFlags = 0;
  uint32_t lastBooksCount = 0;
  uint32_t ageMinutes = 0;
  uint32_t carePoints = 0;
  uint64_t lastSavedSec = 0;
  uint32_t toolXpDay = 0;
  uint32_t toolLastXpSec[kToolXpToolCount] = {};
};

struct ToolResult {
  bool effective = false;
  bool xpAwarded = false;
  bool xpDailyCapReached = false;
  bool xpCooldownActive = false;
  uint32_t xpReadyInSec = 0;
  const char* message = "";
};

constexpr size_t kPersistedStateSize = 64;
constexpr size_t kLegacyStateSize = 28;
extern const uint8_t kMagicV2[4];
extern const uint8_t kMagicV3[4];

inline bool hasSpecies(const PetState& state) { return state.species < SpeciesCount; }
inline bool isStarterSpecies(uint8_t species) { return species < kStarterSpeciesCount; }

const char* speciesName(uint8_t species);
const char* growthName(uint8_t growth);
const char* toolName(uint8_t tool);
uint8_t awardReadingEggs(PetState& state, uint32_t completedBooks);
bool hasBonusTankmate(const PetState& state, uint8_t species);
const char* sleepModeLabel(uint8_t mode);
uint32_t sleepRefreshMinutes(uint8_t mode);
uint8_t cycleSleepMode(uint8_t mode);

uint8_t rankForCare(uint32_t carePoints);
uint8_t growthFor(uint32_t carePoints, uint32_t ageMinutes);
void refreshGrowth(PetState& state);
uint32_t nextGrowthXp(uint8_t growth);
uint32_t nextRankXp(uint8_t rank);
const char* tankmateNameForRank(uint8_t rank);
uint8_t tankmateSpeciesForRank(uint8_t rank);

void advanceMinutes(PetState& state, uint32_t minutes);
bool applyElapsed(PetState& state, uint64_t nowSec);

void addCare(PetState& state, uint32_t points);
void resetToolDay(PetState& state, uint64_t nowSec);
uint32_t toolXpCooldownRemaining(const PetState& state, uint8_t tool, uint64_t nowSec);
bool toolXpDailyCapReached(const PetState& state, uint64_t nowSec);
ToolResult applyTool(PetState& state, uint8_t tool, uint64_t nowSec);

size_t serializePetState(const PetState& state, uint8_t* out, size_t cap);
bool deserializePetState(const uint8_t* data, size_t len, PetState& out, bool* migrated = nullptr);

}  // namespace fishpet
