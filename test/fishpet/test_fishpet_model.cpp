#include <cstdio>
#include <cstring>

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

static PetState makeReady(uint8_t species = Goldfish) {
  PetState s;
  s.species = species;
  s.growth = Egg;
  s.lastSavedSec = 1000;
  return s;
}

static void testNamesAndTiers() {
  CHECK(PetState{}.sleepMode == SleepOff);
  CHECK(PetState{}.seenRank == 1);
  CHECK(std::strcmp(speciesName(Goldfish), "Goldfish") == 0);
  CHECK(std::strcmp(speciesName(Catfish), "Catfish") == 0);
  CHECK(std::strcmp(growthName(Elder), "Elder") == 0);
  CHECK(std::strcmp(toolName(Sleep), "Sleep") == 0);
  CHECK(std::strcmp(toolName(Eggs), "Eggs") == 0);
  CHECK(std::strcmp(toolName(Fresh), "Fresh") == 0);
  CHECK(rankForCare(0) == 1);
  CHECK(rankForCare(25) == 2);
  CHECK(rankForCare(65) == 3);
  CHECK(rankForCare(120) == 4);
  CHECK(rankForCare(200) == 5);
  CHECK(rankForCare(239) == 5);
  CHECK(rankForCare(240) == 6);
  CHECK(rankForCare(319) == 6);
  CHECK(rankForCare(320) == 7);
  CHECK(rankForCare(419) == 7);
  CHECK(rankForCare(420) == 8);
  CHECK(rankForCare(1000) == 8);
  CHECK(growthFor(0, 0) == Egg);
  CHECK(growthFor(5, 0) == Fry);
  CHECK(growthFor(25, 0) == Juvenile);
  CHECK(growthFor(65, 0) == Adult);
  CHECK(growthFor(120, 0) == Elder);
  CHECK(growthFor(0, 5) == Fry);
  CHECK(growthFor(0, 120) == Juvenile);
  CHECK(growthFor(0, 10000) == Juvenile);
  CHECK(nextGrowthXp(Egg) == 5);
  CHECK(nextGrowthXp(Fry) == 25);
  CHECK(nextGrowthXp(Juvenile) == 65);
  CHECK(nextGrowthXp(Adult) == 120);
  CHECK(nextGrowthXp(Elder) == 0);
  CHECK(nextRankXp(1) == 25);
  CHECK(nextRankXp(4) == 200);
  CHECK(nextRankXp(5) == 240);
  CHECK(nextRankXp(6) == 320);
  CHECK(nextRankXp(7) == 420);
  CHECK(nextRankXp(8) == 0);
  CHECK(std::strcmp(tankmateNameForRank(2), "Guppy") == 0);
  CHECK(tankmateSpeciesForRank(5) == Catfish);
  CHECK(std::strcmp(tankmateNameForRank(6), "Neon Tetra") == 0);
  CHECK(tankmateSpeciesForRank(7) == Corydoras);
  CHECK(std::strcmp(speciesName(NeonTetra), "Neon Tetra") == 0);
  CHECK(std::strcmp(speciesName(Corydoras), "Corydoras") == 0);
}

static void testGrowthAndSpeciesInvariant() {
  PetState s = makeReady(Betta);
  addCare(s, 5);
  CHECK(s.growth == Fry);
  CHECK(s.species == Betta);
  addCare(s, 20);
  CHECK(s.growth == Juvenile);
  addCare(s, 40);
  CHECK(s.growth == Adult);
  addCare(s, 55);
  CHECK(s.growth == Elder);
  CHECK(s.species == Betta);
  s.growth = Egg;
  s.carePoints = 0;
  s.ageMinutes = 0;
  refreshGrowth(s);
  CHECK(s.growth == Egg);
  addCare(s, 200);
  CHECK(rankForCare(s.carePoints) == 5);
  CHECK(s.growth == Elder);
  CHECK(s.species == Betta);
}

static void testAdvanceAndSickness() {
  PetState s = makeReady(Molly);
  s.ageMinutes = 0;
  s.hunger = 50;
  s.happy = 50;
  s.algae = 20;
  s.waste = 2;
  advanceMinutes(s, 60);
  CHECK(s.ageMinutes == 60);
  CHECK(s.hunger == 47);
  CHECK(s.happy == 46);  // -1 per 20min decay and -1 for an hour with waste
  CHECK(s.algae == 23);  // +1 base at 45min, +2 waste at 60min
  CHECK(s.sick == 0);
  CHECK(s.species == Molly);
  s.hunger = 10;
  s.happy = 50;
  s.algae = 0;
  s.sick = 0;
  advanceMinutes(s, 1);
  CHECK(s.sick == 1);  // hunger <= 10 checked on every advancement
  s.sick = 0;
  s.hunger = 80;
  s.happy = 10;
  advanceMinutes(s, 1);
  CHECK(s.sick == 1);
  s.sick = 0;
  s.happy = 50;
  s.algae = 79;
  s.ageMinutes = 44;
  advanceMinutes(s, 1);
  CHECK(s.algae == 80);
  CHECK(s.sick == 1);
  s.growth = Fry;
  s.carePoints = 0;
  s.ageMinutes = 4;
  advanceMinutes(s, 1);
  CHECK(s.growth == Fry);  // age 5 can hatch, but never regress
}

static void testApplyElapsed() {
  constexpr uint64_t base = 1800000000ULL;
  PetState s = makeReady(Guppy);
  s.lastSavedSec = base;
  s.ageMinutes = 10;
  CHECK(!applyElapsed(s, base + 59));
  CHECK(s.ageMinutes == 10);
  CHECK(s.lastSavedSec == base);
  CHECK(applyElapsed(s, base + 60));
  CHECK(s.ageMinutes == 11);
  CHECK(s.lastSavedSec == base + 60);
  CHECK(!applyElapsed(s, base + 119));
  CHECK(applyElapsed(s, base + 120));
  CHECK(s.ageMinutes == 12);
  CHECK(s.lastSavedSec == base + 120);

  // Long absence is capped at 7 days; the excess is not replayed later.
  PetState longGap = makeReady(Catfish);
  longGap.lastSavedSec = base;
  longGap.ageMinutes = 0;
  CHECK(applyElapsed(longGap, base + 9ULL * 86400ULL));
  CHECK(longGap.ageMinutes == kOfflineCapMinutes);
  CHECK(longGap.lastSavedSec == base + 9ULL * 86400ULL);
  CHECK(longGap.sick == 1);
  CHECK(!applyElapsed(longGap, base + 9ULL * 86400ULL + 59ULL));

  // Clock rollback rebaselines instead of adding or subtracting time.
  PetState rolled = makeReady(Betta);
  rolled.lastSavedSec = base + 3600;
  rolled.ageMinutes = 5;
  CHECK(!applyElapsed(rolled, base));
  CHECK(rolled.ageMinutes == 5);
  CHECK(rolled.lastSavedSec == base);
  CHECK(!applyElapsed(rolled, 0));
}

static void testToolsAndCooldowns() {
  constexpr uint64_t base = 1800000000ULL;
  PetState s = makeReady(Goldfish);
  s.hunger = 60;
  s.happy = 70;
  s.lastSavedSec = base;
  auto r = applyTool(s, Feed, base);
  CHECK(r.effective && r.xpAwarded);
  CHECK(s.hunger == 85);
  CHECK(s.happy == 75);
  CHECK(s.carePoints == 1);
  CHECK(r.xpReadyInSec == kToolCooldownSec);
  s.hunger = 60;
  r = applyTool(s, Feed, base + 60);
  CHECK(r.effective && !r.xpAwarded);
  CHECK(r.xpCooldownActive);
  CHECK(r.xpReadyInSec == kToolCooldownSec - 60);
  CHECK(s.carePoints == 1);
  s.hunger = 60;
  r = applyTool(s, Feed, base + kToolCooldownSec);
  CHECK(r.effective && r.xpAwarded);
  CHECK(s.carePoints == 2);

  // Every third effective feed leaves waste.
  PetState waste = makeReady(Molly);
  waste.hunger = 0;
  waste.lastSavedSec = base;
  for (int i = 0; i < 3; ++i) {
    waste.hunger = 0;
    applyTool(waste, Feed, base + i * (kToolCooldownSec + 1));
  }
  CHECK(waste.feedTally == 0);
  CHECK(waste.waste == 1);

  // Cleaning and filtering are separate; filtering does not change decor
  // because decor is no longer part of the model at all.
  PetState tools = makeReady(Molly);
  tools.waste = 2;
  tools.algae = 60;
  tools.sick = 1;
  tools.happy = 40;
  tools.lastSavedSec = base;
  r = applyTool(tools, Clean, base);
  CHECK(r.effective && r.xpAwarded);
  CHECK(tools.waste == 0);
  CHECK(tools.algae == 25);
  r = applyTool(tools, Filter, base + 1);
  CHECK(r.effective && r.xpAwarded);
  CHECK(tools.algae == 0);
  CHECK(tools.happy == 48);
  r = applyTool(tools, Medicine, base + 2);
  CHECK(r.effective && r.xpAwarded);
  CHECK(tools.sick == 0);
  r = applyTool(tools, Medicine, base + 3);
  CHECK(!r.effective);
  CHECK(std::strcmp(r.message, "Fish is healthy!") == 0);

  PetState play = makeReady(Guppy);
  play.happy = 50;
  play.hunger = 30;
  play.lastSavedSec = base;
  r = applyTool(play, Play, base);
  CHECK(r.effective);
  CHECK(play.happy == 70);
  CHECK(play.hunger == 29);

  // Daily tool XP cap: 8 effective first-time actions per UTC day.
  PetState cap = makeReady(Goldfish);
  cap.lastSavedSec = base;
  for (int i = 0; i < 8; ++i) {
    cap.hunger = 0;
    auto rr = applyTool(cap, Feed, base + i * (kToolCooldownSec + 1));
    CHECK(rr.effective && rr.xpAwarded);
  }
  CHECK(cap.carePoints == 8);
  cap.hunger = 0;
  r = applyTool(cap, Feed, base + 20 * (kToolCooldownSec + 1));
  CHECK(r.effective && !r.xpAwarded && r.xpDailyCapReached);
  CHECK(cap.carePoints == 8);
  CHECK(toolXpDailyCapReached(cap, base + 20 * (kToolCooldownSec + 1)));
  // Next UTC day resets the trickle reward.
  const uint64_t nextDay = ((base / 86400ULL) + 1ULL) * 86400ULL + 5;
  cap.hunger = 0;
  r = applyTool(cap, Feed, nextDay);
  CHECK(r.effective && r.xpAwarded);
  CHECK(cap.carePoints == 9);

  // Invalid wall clock increases stats but never grants tool XP.
  PetState badClock = makeReady(Guppy);
  badClock.hunger = 0;
  r = applyTool(badClock, Feed, 0);
  CHECK(r.effective && !r.xpAwarded);
  CHECK(badClock.carePoints == 0);
  CHECK(badClock.species == Guppy);
  CHECK(badClock.growth >= Egg);
}

static void testSerializationAndMigration() {
  PetState s;
  s.species = Betta;
  s.growth = Adult;
  s.seenGrowth = Juvenile;
  s.seenRank = 2;
  s.hunger = 42;
  s.algae = 17;
  s.happy = 66;
  s.sick = 1;
  s.waste = 2;
  s.sleepMode = Sleep60m;
  s.feedTally = 2;
  s.toolXpToday = 3;
  s.ageMinutes = 12345;
  s.carePoints = 90;
  s.lastSavedSec = 1800000123ULL;
  s.toolXpDay = 20833;
  for (int i = 0; i < kToolXpToolCount; ++i) s.toolLastXpSec[i] = 1700000000U + i;
  s.eggCount = 4;
  s.bonusTankmates = static_cast<uint8_t>((1u << NeonTetra) | (1u << Guppy));
  s.eggFlags = static_cast<uint8_t>(kEggFlagInitialized | (2u << kEggCadenceShift));
  s.lastBooksCount = 1234;
  uint8_t buf[kPersistedStateSize];
  CHECK(serializePetState(s, buf, sizeof(buf)) == kPersistedStateSize);
  CHECK(std::memcmp(buf, kMagicV4, 4) == 0);
  PetState out;
  bool migrated = true;
  CHECK(deserializePetState(buf, sizeof(buf), out, &migrated));
  CHECK(!migrated);
  CHECK(out.species == Betta && out.growth == Adult);
  CHECK(out.seenGrowth == Juvenile && out.seenRank == 2);
  CHECK(out.hunger == 42 && out.algae == 17 && out.happy == 66);
  CHECK(out.sick == 1 && out.waste == 2 && out.sleepMode == Sleep60m);
  CHECK(out.feedTally == 2 && out.toolXpToday == 3);
  CHECK(out.ageMinutes == 12345 && out.carePoints == 90);
  CHECK(out.lastSavedSec == 1800000123ULL);
  CHECK(out.toolXpDay == 20833);
  for (int i = 0; i < kToolXpToolCount; ++i) CHECK(out.toolLastXpSec[i] == 1700000000U + i);

  // Expanded species/rank range: FSH3 keeps the new species IDs and seenRank
  // up to kMaxTankRank (8), clamps corrupt higher seenRank bytes and rejects
  // an out-of-range species byte.
  PetState high;
  high.species = NeonTetra;
  high.growth = Elder;
  high.seenGrowth = Elder;
  high.seenRank = kMaxTankRank;
  high.carePoints = 420;
  high.sleepMode = SleepStatic;
  high.lastSavedSec = 1800000222ULL;
  uint8_t highBuf[kPersistedStateSize];
  CHECK(serializePetState(high, highBuf, sizeof(highBuf)) == kPersistedStateSize);
  PetState highOut;
  CHECK(deserializePetState(highBuf, sizeof(highBuf), highOut));
  CHECK(highOut.species == NeonTetra && highOut.seenRank == kMaxTankRank);
  CHECK(rankForCare(highOut.carePoints) == kMaxTankRank);
  highBuf[15] = 250;
  CHECK(deserializePetState(highBuf, sizeof(highBuf), highOut));
  CHECK(highOut.seenRank == kMaxTankRank);
  highBuf[4] = SpeciesUnset;
  CHECK(deserializePetState(highBuf, sizeof(highBuf), highOut));
  CHECK(!hasSpecies(highOut));

  // Legacy FSH2: stage 2 maps to Goldfish/Juvenile, stage 5 to Molly/Elder,
  // and old live intervals 15m/30m collapse to 30m while 1h stays 1h.
  uint8_t legacy[kLegacyStateSize] = {};
  std::memcpy(legacy, kMagicV2, 4);
  legacy[4] = 2;
  legacy[5] = 77;
  legacy[6] = 33;
  legacy[7] = 88;
  legacy[8] = 1;
  legacy[9] = 2;
  legacy[10] = 2;  // old 15m -> new 30m
  legacy[11] = 9;  // old animation frame, ignored
  uint32_t age = 180;
  uint32_t care = 70;
  uint64_t saved = 1800000000ULL;
  std::memcpy(legacy + 12, &age, 4);
  std::memcpy(legacy + 16, &care, 4);
  std::memcpy(legacy + 20, &saved, 8);
  PetState migratedOut;
  migrated = false;
  CHECK(deserializePetState(legacy, sizeof(legacy), migratedOut, &migrated));
  CHECK(migrated);
  CHECK(migratedOut.species == Goldfish);
  CHECK(migratedOut.growth == Adult);  // care 70 is Adult, not regressed to Juvenile
  CHECK(migratedOut.seenGrowth == Adult);
  CHECK(migratedOut.seenRank == 3);
  CHECK(migratedOut.sleepMode == Sleep30m);
  CHECK(migratedOut.hunger == 77 && migratedOut.algae == 33 && migratedOut.happy == 88);
  CHECK(migratedOut.sick == 1 && migratedOut.waste == 2);
  CHECK(migratedOut.carePoints == 70 && migratedOut.ageMinutes == 180);

  legacy[4] = 0;   // Old Egg has no encoded species.
  legacy[10] = 4;  // old 1h -> new 1h
  age = 0;
  care = 0;
  std::memcpy(legacy + 12, &age, 4);
  std::memcpy(legacy + 16, &care, 4);
  CHECK(deserializePetState(legacy, sizeof(legacy), migratedOut, &migrated));
  CHECK(migratedOut.species == SpeciesUnset);
  CHECK(migratedOut.growth == Egg);
  CHECK(migratedOut.sleepMode == Sleep60m);
  legacy[4] = 1;
  age = 10;
  care = 5;
  std::memcpy(legacy + 12, &age, 4);
  std::memcpy(legacy + 16, &care, 4);
  CHECK(deserializePetState(legacy, sizeof(legacy), migratedOut, &migrated));
  CHECK(migratedOut.species == SpeciesUnset);
  CHECK(migratedOut.growth == Fry);

  uint8_t corrupt[64] = {};
  std::memcpy(corrupt, "BAD!", 4);
  CHECK(!deserializePetState(corrupt, sizeof(corrupt), out));
  CHECK(!deserializePetState(nullptr, 0, out));
}

static void testReadingEggs() {
  PetState s;
  CHECK(eggCadenceIndex(s) == 0 && eggCadenceBooks(s) == 3);
  setEggCadence(s, 1);
  CHECK(eggCadenceIndex(s) == 1 && eggCadenceBooks(s) == 5);
  setEggCadence(s, 2);
  CHECK(eggCadenceIndex(s) == 2 && eggCadenceBooks(s) == 10);
  setEggCadence(s, 3);
  CHECK(eggCadenceIndex(s) == 2 && eggCadenceBooks(s) == 10);
  s = PetState{};
  CHECK((s.eggFlags & kEggFlagInitialized) == 0);
  CHECK(awardReadingEggs(s, 2) == 0);
  CHECK(s.eggCount == 0);
  CHECK((s.eggFlags & kEggFlagInitialized) != 0);
  CHECK(s.lastBooksCount == 2);
  CHECK(awardReadingEggs(s, 4) == 0);
  CHECK(s.eggCount == 0 && s.lastBooksCount == 2);
  CHECK(awardReadingEggs(s, 5) == 1);
  CHECK(s.eggCount == 1 && s.lastBooksCount == 5);
  CHECK(awardReadingEggs(s, 5) == 0);
  CHECK(awardReadingEggs(s, 8) == 1);
  CHECK(s.eggCount == 2 && s.lastBooksCount == 8);
  CHECK(awardReadingEggs(s, 2) == 0);  // A lower reading count must not regress or award.
  CHECK(s.eggCount == 2 && s.lastBooksCount == 8);
  CHECK(awardReadingEggs(s, 11) == 1);
  CHECK(s.eggCount == 3 && s.lastBooksCount == 11);

  PetState backfill;
  CHECK(awardReadingEggs(backfill, 100) == kInitialMysteryEggBackfillCap);
  CHECK(backfill.eggCount == kInitialMysteryEggBackfillCap);
  CHECK(backfill.lastBooksCount == 100);

  PetState capped;
  capped.eggFlags = kEggFlagInitialized;
  CHECK(awardReadingEggs(capped, 30) == kMaxPendingMysteryEggs);
  CHECK(capped.eggCount == kMaxPendingMysteryEggs);
  CHECK(capped.lastBooksCount == 27);
  CHECK(awardReadingEggs(capped, 33) == 0);
  CHECK(capped.eggCount == kMaxPendingMysteryEggs);
  CHECK(capped.lastBooksCount == 27);
  capped.eggCount = static_cast<uint8_t>(kMaxPendingMysteryEggs - 1);
  CHECK(awardReadingEggs(capped, 33) == 1);
  CHECK(capped.eggCount == kMaxPendingMysteryEggs);
  CHECK(capped.lastBooksCount == 30);

  PetState fiveBook;
  fiveBook.eggFlags = kEggFlagInitialized;
  setEggCadence(fiveBook, 1);
  CHECK(awardReadingEggs(fiveBook, 9) == 1);
  CHECK(fiveBook.eggCount == 1 && fiveBook.lastBooksCount == 5);
  CHECK(awardReadingEggs(fiveBook, 14) == 1);
  CHECK(fiveBook.eggCount == 2 && fiveBook.lastBooksCount == 10);

  PetState tenBook;
  tenBook.eggFlags = kEggFlagInitialized;
  setEggCadence(tenBook, 2);
  CHECK(awardReadingEggs(tenBook, 9) == 0);
  CHECK(awardReadingEggs(tenBook, 19) == 1);
  CHECK(tenBook.eggCount == 1 && tenBook.lastBooksCount == 10);

  PetState backfillTen;
  setEggCadence(backfillTen, 2);
  CHECK(awardReadingEggs(backfillTen, 100) == kInitialMysteryEggBackfillCap);
  CHECK(backfillTen.eggCount == kInitialMysteryEggBackfillCap && backfillTen.lastBooksCount == 100);

  PetState masks;
  masks.bonusTankmates = static_cast<uint8_t>((1u << Guppy) | (1u << Betta));
  CHECK(hasBonusTankmate(masks, Guppy));
  CHECK(!hasBonusTankmate(masks, Betta));
  CHECK(!hasBonusTankmate(masks, Molly));
}

static void testSleepModes() {
  CHECK(std::strcmp(sleepModeLabel(SleepOff), "OFF") == 0);
  CHECK(std::strcmp(sleepModeLabel(SleepStatic), "ON") == 0);
  CHECK(std::strcmp(sleepModeLabel(Sleep30m), "30m") == 0);
  CHECK(std::strcmp(sleepModeLabel(Sleep60m), "1h") == 0);
  CHECK(sleepRefreshMinutes(SleepOff) == 0);
  CHECK(sleepRefreshMinutes(SleepStatic) == 0);
  CHECK(sleepRefreshMinutes(Sleep30m) == 30);
  CHECK(sleepRefreshMinutes(Sleep60m) == 60);
  uint8_t m = SleepOff;
  m = cycleSleepMode(m);
  CHECK(m == SleepStatic);
  m = cycleSleepMode(m);
  CHECK(m == Sleep30m);
  m = cycleSleepMode(m);
  CHECK(m == Sleep60m);
  m = cycleSleepMode(m);
  CHECK(m == SleepOff);
}

static void testBadgesAndRareBlindBox() {
  PetState s = makeReady(Goldfish);
  ReadingStatsSnapshot empty;
  CHECK(awardReadingBadges(s, empty) == 0);
  CHECK(unlockedBadgeCount(s) == 0 && s.specialEggCount == 0);

  ReadingStatsSnapshot mid;
  mid.completedBooks = 2;       // First Finish
  mid.totalPagesTurned = 500;   // Steady Reader
  mid.totalReadingSeconds = 5UL * 3600UL;  // Deep Session
  mid.longestReadingStreak = 7; // Week Streak
  CHECK(awardReadingBadges(s, mid) == 4);
  CHECK(unlockedBadgeCount(s) == 4 && s.specialEggCount == 4);
  // Re-evaluating same stats awards nothing twice.
  CHECK(awardReadingBadges(s, mid) == 0 && s.specialEggCount == 4);

  // Open all 4 special eggs -> 4 distinct rare items unlocked.
  for (int i = 0; i < 4; ++i) {
    const uint8_t item = openSpecialEgg(s, static_cast<uint32_t>(i * 7 + 3));
    CHECK(item < kRareCount);
    CHECK(isRareUnlocked(s, item));
  }
  CHECK(s.specialEggCount == 0 && unlockedRareCount(s) == 4);

  // Unlock all remaining badges & verify fallback +10 Care when all 11 rares are owned.
  ReadingStatsSnapshot all;
  all.completedBooks = 20;
  all.totalPagesTurned = 3000;
  all.totalReadingSeconds = 50UL * 3600UL;
  all.longestReadingStreak = 35;
  CHECK(awardReadingBadges(s, all) == 7);
  CHECK(unlockedBadgeCount(s) == kBadgeCount && s.specialEggCount == 7);
  for (int i = 0; i < 7; ++i) {
    const uint8_t item = openSpecialEgg(s, static_cast<uint32_t>(i));
    CHECK(item < kRareCount);
  }
  // Open all 11 special eggs -> all 11 rare items unlocked, then extra egg unlocks
  // endgame substrate + awards +10 Care.
  CHECK(unlockedRareCount(s) == kRareCount && s.specialEggCount == 0);
  CHECK(substrateUnlockCount(s) == 1);
  s.specialEggCount = 1;
  const uint32_t careBefore = s.carePoints;
  bool unlockedSub = false;
  CHECK(openSpecialEgg(s, 0, &unlockedSub) == RareUnset);
  CHECK(unlockedSub);
  CHECK(substrateUnlockCount(s) == 2 && substrateStyle(s) == SubstrateDarkGravel);
  CHECK(s.carePoints == careBefore + kSpecialEggTreatCare);

  // Loadout visibility toggle & Aquascape preset cycling.
  CHECK(isRareVisible(s, RareTorii));
  toggleRareVisible(s, RareTorii);
  CHECK(!isRareVisible(s, RareTorii));
  CHECK(cycleAquascapePreset(s) == PresetZen);
  CHECK(isRareVisible(s, RareTorii) && !isRareVisible(s, RareAmphora));

  // Round-trip FSH4 serialization preserves badges, rare unlocks, hidden mask,
  // tankStyleBits (substrate + preset), and special egg count.
  s.specialEggCount = 3;
  uint8_t buf[kPersistedStateSize];
  CHECK(serializePetState(s, buf, sizeof(buf)) == kPersistedStateSize);
  CHECK(std::memcmp(buf, kMagicV4, 4) == 0);
  PetState out;
  bool migrated = false;
  CHECK(deserializePetState(buf, sizeof(buf), out, &migrated));
  CHECK(!migrated);
  CHECK(out.unlockedBadgesMask == s.unlockedBadgesMask);
  CHECK(out.rareUnlocksMask == s.rareUnlocksMask);
  CHECK(out.rareHiddenMask == s.rareHiddenMask);
  CHECK(out.tankStyleBits == s.tankStyleBits);
  CHECK(out.specialEggCount == 3);
  CHECK(aquascapePreset(out) == PresetZen);
  CHECK(substrateStyle(out) == SubstrateDarkGravel);
  CHECK(substrateUnlockCount(out) == 2);
}

int main() {
  testNamesAndTiers();
  testGrowthAndSpeciesInvariant();
  testAdvanceAndSickness();
  testApplyElapsed();
  testToolsAndCooldowns();
  testSerializationAndMigration();
  testReadingEggs();
  testBadgesAndRareBlindBox();
  testSleepModes();
  if (failures != 0) {
    std::fprintf(stderr, "%d Fish Tank model test(s) failed\n", failures);
    return 1;
  }
  std::printf("Fish Tank model tests passed\n");
  return 0;
}
