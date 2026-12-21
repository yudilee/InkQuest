#include "FishPetState.h"

#include <algorithm>
#include <cstring>

namespace fishpet {

const uint8_t kMagicV2[4] = {'F', 'S', 'H', '2'};
const uint8_t kMagicV3[4] = {'F', 'S', 'H', '3'};

namespace {

constexpr uint16_t kPersistedAgeOffset = 16;
constexpr uint16_t kPersistedCareOffset = 20;
constexpr uint16_t kPersistedLastSavedOffset = 24;
constexpr uint16_t kPersistedToolXpDayOffset = 32;
constexpr uint16_t kPersistedToolLastXpOffset = 36;
// The former trailing padding/reserved area of the 64-byte FSH3 record now
// carries reading-egg state. Older saves leave these bytes zero.
constexpr uint16_t kPersistedLastBooksOffset = 56;
constexpr uint16_t kPersistedEggCountOffset = 60;
constexpr uint16_t kPersistedBonusTankmatesOffset = 61;
constexpr uint16_t kPersistedEggFlagsOffset = 62;

const char* const kSpeciesNames[SpeciesCount] = {"Goldfish",   "Guppy",   "Betta",      "Molly",
                                                 "Pufferfish", "Catfish", "Neon Tetra", "Corydoras"};
const char* const kGrowthNames[GrowthCount] = {"Egg", "Fry", "Juvenile", "Adult", "Elder"};
const char* const kToolNames[ToolCount] = {"Feed",  "Clean", "Filter", "Medicine", "Play",
                                           "Light", "Sleep", "Eggs",   "Fresh"};

bool validClock(uint64_t nowSec) { return nowSec >= kValidEpochSec; }

uint32_t utcDay(uint64_t nowSec) { return static_cast<uint32_t>(nowSec / 86400ULL); }

uint32_t readU32(const uint8_t* p) {
  uint32_t v = 0;
  std::memcpy(&v, p, sizeof(v));
  return v;
}

uint64_t readU64(const uint8_t* p) {
  uint64_t v = 0;
  std::memcpy(&v, p, sizeof(v));
  return v;
}

void writeU32(uint8_t* p, uint32_t v) { std::memcpy(p, &v, sizeof(v)); }
void writeU64(uint8_t* p, uint64_t v) { std::memcpy(p, &v, sizeof(v)); }

bool deserializeV3(const uint8_t* data, size_t len, PetState& out) {
  if (len < kPersistedStateSize) return false;
  out = PetState{};
  out.species = data[4];
  if (out.species >= SpeciesCount) out.species = SpeciesUnset;
  out.growth = std::min<uint8_t>(data[5], GrowthCount - 1);
  out.seenGrowth = std::min<uint8_t>(data[14], GrowthCount - 1);
  if (out.seenGrowth > out.growth) out.seenGrowth = out.growth;
  out.seenRank = data[15];
  if (out.seenRank < 1) out.seenRank = 1;
  if (out.seenRank > kMaxTankRank) out.seenRank = kMaxTankRank;
  out.hunger = std::min<uint8_t>(data[6], 100);
  out.algae = std::min<uint8_t>(data[7], 100);
  out.happy = std::min<uint8_t>(data[8], 100);
  out.sick = data[9] ? 1 : 0;
  out.waste = std::min<uint8_t>(data[10], 3);
  out.sleepMode = std::min<uint8_t>(data[11], SleepModeCount - 1);
  out.feedTally = static_cast<uint8_t>(data[12] % 3);
  out.toolXpToday = std::min<uint8_t>(data[13], kDailyToolXpCap);
  out.ageMinutes = readU32(data + kPersistedAgeOffset);
  out.carePoints = readU32(data + kPersistedCareOffset);
  const uint8_t actualRank = rankForCare(out.carePoints);
  if (out.seenRank > actualRank) out.seenRank = actualRank;
  out.lastSavedSec = readU64(data + kPersistedLastSavedOffset);
  out.toolXpDay = readU32(data + kPersistedToolXpDayOffset);
  for (uint8_t i = 0; i < kToolXpToolCount; ++i) {
    out.toolLastXpSec[i] = readU32(data + kPersistedToolLastXpOffset + i * 4);
  }
  out.lastBooksCount = readU32(data + kPersistedLastBooksOffset);
  out.eggCount = std::min<uint8_t>(data[kPersistedEggCountOffset], kMaxPendingMysteryEggs);
  out.bonusTankmates = data[kPersistedBonusTankmatesOffset] & kEggEligibleTankmateMask;
  out.eggFlags = data[kPersistedEggFlagsOffset] & kEggFlagInitialized;
  refreshGrowth(out);
  return true;
}

bool deserializeV2(const uint8_t* data, size_t len, PetState& out) {
  if (len < kLegacyStateSize) return false;
  out = PetState{};
  const uint8_t legacyStage = std::min<uint8_t>(data[4], 5);
  static const uint8_t kLegacySpecies[6] = {SpeciesUnset, SpeciesUnset, Goldfish, Guppy, Betta, Molly};
  static const uint8_t kLegacyGrowth[6] = {Egg, Fry, Juvenile, Adult, Adult, Elder};
  const uint8_t legacySleep = data[10];
  out.species = kLegacySpecies[legacyStage];
  out.growth = kLegacyGrowth[legacyStage];
  out.hunger = std::min<uint8_t>(data[5], 100);
  out.algae = std::min<uint8_t>(data[6], 100);
  out.happy = std::min<uint8_t>(data[7], 100);
  out.sick = data[8] ? 1 : 0;
  out.waste = std::min<uint8_t>(data[9], 3);
  // Legacy modes: 0 OFF, 1 ON static, 2 15m, 3 30m, 4 1h.
  // New modes:   0 OFF, 1 ON static, 2 30m, 3 1h. 15m is retired.
  if (legacySleep == 0) {
    out.sleepMode = SleepOff;
  } else if (legacySleep == 1) {
    out.sleepMode = SleepStatic;
  } else if (legacySleep == 2 || legacySleep == 3) {
    out.sleepMode = Sleep30m;
  } else {
    out.sleepMode = Sleep60m;
  }
  out.feedTally = 0;
  out.toolXpToday = 0;
  out.ageMinutes = readU32(data + 12);
  out.carePoints = readU32(data + 16);
  out.lastSavedSec = readU64(data + 20);
  refreshGrowth(out);
  out.seenGrowth = out.growth;
  out.seenRank = rankForCare(out.carePoints);
  return true;
}

bool canAwardToolXp(const PetState& state, uint8_t tool, uint64_t nowSec, bool& capReached, uint32_t& remainingSec) {
  capReached = false;
  remainingSec = 0;
  if (!validClock(nowSec) || tool >= kToolXpToolCount) return false;
  const uint32_t day = utcDay(nowSec);
  const uint8_t usedToday = (state.toolXpDay == day) ? state.toolXpToday : 0;
  if (usedToday >= kDailyToolXpCap) {
    capReached = true;
    return false;
  }
  const uint32_t last = state.toolLastXpSec[tool];
  if (last != 0) {
    if (nowSec == last) {
      remainingSec = kToolCooldownSec;
      return false;
    }
    if (nowSec > last) {
      const uint64_t elapsed = nowSec - last;
      if (elapsed < kToolCooldownSec) {
        remainingSec = static_cast<uint32_t>(kToolCooldownSec - elapsed);
        return false;
      }
    }
  }
  return true;
}

}  // namespace

const char* speciesName(uint8_t species) { return (species < SpeciesCount) ? kSpeciesNames[species] : "Unknown"; }

const char* growthName(uint8_t growth) { return (growth < GrowthCount) ? kGrowthNames[growth] : "Unknown"; }

const char* toolName(uint8_t tool) { return (tool < ToolCount) ? kToolNames[tool] : "Tool"; }

bool hasBonusTankmate(const PetState& state, uint8_t species) {
  return species < SpeciesCount && species != Betta && (state.bonusTankmates & (1u << species)) != 0;
}

uint8_t awardReadingEggs(PetState& state, uint32_t completedBooks) {
  uint8_t added = 0;
  if ((state.eggFlags & kEggFlagInitialized) == 0) {
    const uint32_t earned = completedBooks / kBooksPerMysteryEgg;
    const uint32_t capped = std::min<uint32_t>(earned, kInitialMysteryEggBackfillCap);
    const uint8_t room =
        (state.eggCount < kMaxPendingMysteryEggs) ? static_cast<uint8_t>(kMaxPendingMysteryEggs - state.eggCount) : 0;
    added = static_cast<uint8_t>(std::min<uint32_t>(capped, room));
    state.eggCount = static_cast<uint8_t>(state.eggCount + added);
    state.lastBooksCount = completedBooks;
    state.eggFlags |= kEggFlagInitialized;
    return added;
  }
  if (completedBooks <= state.lastBooksCount) return 0;
  const uint32_t earned = (completedBooks - state.lastBooksCount) / kBooksPerMysteryEgg;
  if (earned == 0) return 0;
  const uint8_t room =
      (state.eggCount < kMaxPendingMysteryEggs) ? static_cast<uint8_t>(kMaxPendingMysteryEggs - state.eggCount) : 0;
  added = static_cast<uint8_t>(std::min<uint32_t>(earned, room));
  state.eggCount = static_cast<uint8_t>(state.eggCount + added);
  // Only consume the milestones that actually fit; when the user opens an egg,
  // the remaining reading progress can be awarded on the next collection.
  state.lastBooksCount += static_cast<uint32_t>(added) * kBooksPerMysteryEgg;
  return added;
}

const char* sleepModeLabel(uint8_t mode) {
  switch (mode) {
    case SleepOff:
      return "OFF";
    case SleepStatic:
      return "ON";
    case Sleep30m:
      return "30m";
    case Sleep60m:
      return "1h";
    default:
      return "OFF";
  }
}

uint32_t sleepRefreshMinutes(uint8_t mode) {
  switch (mode) {
    case Sleep30m:
      return 30;
    case Sleep60m:
      return 60;
    default:
      return 0;
  }
}

uint8_t cycleSleepMode(uint8_t mode) {
  const uint8_t next = static_cast<uint8_t>((mode + 1) % SleepModeCount);
  return next;
}

uint8_t rankForCare(uint32_t carePoints) {
  if (carePoints < 25) return 1;
  if (carePoints < 65) return 2;
  if (carePoints < 120) return 3;
  if (carePoints < 200) return 4;
  if (carePoints < 240) return 5;
  if (carePoints < 320) return 6;
  if (carePoints < 420) return 7;
  return kMaxTankRank;
}

uint8_t growthFor(uint32_t carePoints, uint32_t ageMinutes) {
  if (carePoints >= 120) return Elder;
  if (carePoints >= 65) return Adult;
  if (carePoints >= 25 || ageMinutes >= 120) return Juvenile;
  if (carePoints >= 5 || ageMinutes >= 5) return Fry;
  return Egg;
}

void refreshGrowth(PetState& state) {
  const uint8_t target = growthFor(state.carePoints, state.ageMinutes);
  if (target > state.growth) state.growth = target;
}

uint32_t nextGrowthXp(uint8_t growth) {
  switch (growth) {
    case Egg:
      return 5;
    case Fry:
      return 25;
    case Juvenile:
      return 65;
    case Adult:
      return 120;
    default:
      return 0;
  }
}

uint32_t nextRankXp(uint8_t rank) {
  switch (rank) {
    case 1:
      return 25;
    case 2:
      return 65;
    case 3:
      return 120;
    case 4:
      return 200;
    case 5:
      return 240;
    case 6:
      return 320;
    case 7:
      return 420;
    default:
      return 0;
  }
}

const char* tankmateNameForRank(uint8_t rank) {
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
      return "Neon Tetra";
    case 7:
      return "Corydoras";
    case 8:
      return "Betta";
    default:
      return "";
  }
}

uint8_t tankmateSpeciesForRank(uint8_t rank) {
  switch (rank) {
    case 2:
      return Guppy;
    case 3:
      return Molly;
    case 4:
      return Pufferfish;
    case 5:
      return Catfish;
    case 6:
      return NeonTetra;
    case 7:
      return Corydoras;
    case 8:
      return Betta;
    default:
      return SpeciesUnset;
  }
}

void advanceMinutes(PetState& state, uint32_t minutes) {
  if (minutes == 0) return;
  const uint64_t oldAge = state.ageMinutes;
  const uint64_t newAge = oldAge + minutes;
  state.ageMinutes = static_cast<uint32_t>(std::min<uint64_t>(newAge, 0xFFFFFFFFULL));

  const uint32_t hungerDrop = static_cast<uint32_t>(newAge / 20 - oldAge / 20);
  const uint32_t baseHappyDrop = static_cast<uint32_t>(newAge / 20 - oldAge / 20);
  const uint64_t wasteHours = newAge / 60 - oldAge / 60;
  const uint32_t happyDrop = baseHappyDrop + ((state.waste > 0) ? static_cast<uint32_t>(wasteHours) : 0U);
  const uint32_t algaeBase = static_cast<uint32_t>(newAge / 45 - oldAge / 45);
  const uint64_t wasteEvents = wasteHours;

  state.hunger = (state.hunger > hungerDrop) ? static_cast<uint8_t>(state.hunger - hungerDrop) : 0;
  state.happy = (state.happy > happyDrop) ? static_cast<uint8_t>(state.happy - happyDrop) : 0;
  const uint64_t algaeAdd = static_cast<uint64_t>(algaeBase) + wasteEvents * state.waste;
  state.algae = static_cast<uint8_t>(std::min<uint64_t>(100, state.algae + algaeAdd));
  if (state.hunger <= 10 || state.happy <= 10 || state.algae >= 80) state.sick = 1;
  refreshGrowth(state);
}

bool applyElapsed(PetState& state, uint64_t nowSec) {
  if (!validClock(nowSec)) return false;
  if (state.lastSavedSec == 0) {
    state.lastSavedSec = nowSec;
    return false;
  }
  if (nowSec < state.lastSavedSec) {
    state.lastSavedSec = nowSec;
    return false;
  }
  const uint64_t delta = nowSec - state.lastSavedSec;
  uint64_t minutes = delta / 60;
  if (minutes == 0) return false;
  if (minutes > kOfflineCapMinutes) {
    minutes = kOfflineCapMinutes;
    state.lastSavedSec = nowSec;
  } else {
    state.lastSavedSec += minutes * 60;
  }
  advanceMinutes(state, static_cast<uint32_t>(minutes));
  return true;
}

void addCare(PetState& state, uint32_t points) {
  state.carePoints += points;
  refreshGrowth(state);
}

void resetToolDay(PetState& state, uint64_t nowSec) {
  if (!validClock(nowSec)) return;
  const uint32_t day = utcDay(nowSec);
  if (state.toolXpDay != day) {
    state.toolXpDay = day;
    state.toolXpToday = 0;
  }
}

uint32_t toolXpCooldownRemaining(const PetState& state, uint8_t tool, uint64_t nowSec) {
  if (!validClock(nowSec) || tool >= kToolXpToolCount) return 0;
  const uint32_t last = state.toolLastXpSec[tool];
  if (last == 0) return 0;
  if (nowSec == last) return kToolCooldownSec;
  if (nowSec < last) return 0;  // Clock rolled back; allow a fresh award.
  const uint64_t elapsed = nowSec - last;
  return (elapsed < kToolCooldownSec) ? static_cast<uint32_t>(kToolCooldownSec - elapsed) : 0;
}

bool toolXpDailyCapReached(const PetState& state, uint64_t nowSec) {
  if (!validClock(nowSec)) return false;
  const uint32_t day = utcDay(nowSec);
  const uint8_t used = (state.toolXpDay == day) ? state.toolXpToday : 0;
  return used >= kDailyToolXpCap;
}

ToolResult applyTool(PetState& state, uint8_t tool, uint64_t nowSec) {
  ToolResult result;
  if (tool > Play) return result;

  resetToolDay(state, nowSec);
  bool effective = false;
  const char* message = "";

  switch (tool) {
    case Feed:
      if (state.hunger >= 90) {
        message = "Fish is full!";
      } else {
        state.hunger = static_cast<uint8_t>(std::min(100, static_cast<int>(state.hunger) + 25));
        state.happy = static_cast<uint8_t>(std::min(100, static_cast<int>(state.happy) + 5));
        state.feedTally = static_cast<uint8_t>((state.feedTally + 1) % 3);
        if (state.feedTally == 0 && state.waste < 3) ++state.waste;
        effective = true;
        message = "Feeding flakes!";
      }
      break;

    case Clean:
      if (state.waste == 0 && state.algae < 15) {
        message = "Already spotless!";
      } else {
        state.waste = 0;
        state.algae = (state.algae > 35) ? static_cast<uint8_t>(state.algae - 35) : 0;
        effective = true;
        message = "Cleaned up!";
      }
      break;

    case Filter:
      if (state.algae >= 15) {
        state.algae = (state.algae > 25) ? static_cast<uint8_t>(state.algae - 25) : 0;
        state.happy = static_cast<uint8_t>(std::min(100, static_cast<int>(state.happy) + 8));
        effective = true;
        message = "Water filtered!";
      } else {
        message = "Water is clear!";
      }
      break;

    case Medicine:
      if (state.sick) {
        state.sick = 0;
        state.happy = static_cast<uint8_t>(std::min(100, static_cast<int>(state.happy) + 20));
        effective = true;
        message = "Feels better!";
      } else {
        message = "Fish is healthy!";
      }
      break;

    case Play: {
      const bool happyImproved = state.happy < 95;
      if (happyImproved) {
        state.happy = static_cast<uint8_t>(std::min(100, static_cast<int>(state.happy) + 20));
        if (state.hunger > 5) --state.hunger;
        effective = true;
        message = "Playing with pearl!";
      } else {
        message = "Already happy!";
      }
      break;
    }

    default:
      break;
  }

  result.effective = effective;
  result.message = message;
  if (!effective) return result;

  bool capReached = false;
  uint32_t remaining = 0;
  if (canAwardToolXp(state, tool, nowSec, capReached, remaining)) {
    state.toolLastXpSec[tool] = static_cast<uint32_t>(nowSec);
    ++state.toolXpToday;
    addCare(state, 1);
    result.xpAwarded = true;
    result.xpReadyInSec = kToolCooldownSec;
  } else {
    result.xpDailyCapReached = capReached;
    result.xpCooldownActive = !capReached && validClock(nowSec) && remaining > 0;
    result.xpReadyInSec = remaining;
  }
  return result;
}

size_t serializePetState(const PetState& state, uint8_t* out, size_t cap) {
  if (!out || cap < kPersistedStateSize) return 0;
  std::memset(out, 0, kPersistedStateSize);
  std::memcpy(out, kMagicV3, 4);
  out[4] = state.species;
  out[5] = state.growth;
  out[6] = state.hunger;
  out[7] = state.algae;
  out[8] = state.happy;
  out[9] = state.sick ? 1 : 0;
  out[10] = state.waste;
  out[11] = state.sleepMode;
  out[12] = state.feedTally;
  out[13] = state.toolXpToday;
  out[14] = state.seenGrowth;
  out[15] = state.seenRank;
  writeU32(out + kPersistedAgeOffset, state.ageMinutes);
  writeU32(out + kPersistedCareOffset, state.carePoints);
  writeU64(out + kPersistedLastSavedOffset, state.lastSavedSec);
  writeU32(out + kPersistedToolXpDayOffset, state.toolXpDay);
  for (uint8_t i = 0; i < kToolXpToolCount; ++i) {
    writeU32(out + kPersistedToolLastXpOffset + i * 4, state.toolLastXpSec[i]);
  }
  writeU32(out + kPersistedLastBooksOffset, state.lastBooksCount);
  out[kPersistedEggCountOffset] = std::min<uint8_t>(state.eggCount, kMaxPendingMysteryEggs);
  out[kPersistedBonusTankmatesOffset] = state.bonusTankmates & kEggEligibleTankmateMask;
  out[kPersistedEggFlagsOffset] = state.eggFlags & kEggFlagInitialized;
  return kPersistedStateSize;
}

bool deserializePetState(const uint8_t* data, size_t len, PetState& out, bool* migrated) {
  if (migrated) *migrated = false;
  if (!data) return false;
  if (len >= kPersistedStateSize && std::memcmp(data, kMagicV3, 4) == 0) {
    return deserializeV3(data, len, out);
  }
  if (len >= kLegacyStateSize && std::memcmp(data, kMagicV2, 4) == 0) {
    const bool ok = deserializeV2(data, len, out);
    if (ok && migrated) *migrated = true;
    return ok;
  }
  return false;
}

}  // namespace fishpet
