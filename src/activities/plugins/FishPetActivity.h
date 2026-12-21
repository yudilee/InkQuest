#pragma once

#include <GfxRenderer.h>

#include <cstdint>
#include <string>

#include "FishPetCommunity.h"
#include "FishPetLayout.h"
#include "FishPetState.h"
#include "activities/Activity.h"
#include "components/OptionPopup.h"

class FishPetActivity final : public Activity {
 public:
  FishPetActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool skipLoopDelay() override { return false; }
  uint8_t inputPollDelayMs() const override { return (paused_ || sleeping_) ? 250 : 80; }

 private:
  fishpet::PetState pet_;

  bool choosingSpecies_ = false;
  int speciesChoiceIdx_ = 0;
  bool loadedFromFile_ = false;
  bool dirty_ = false;
  bool milestoneSave_ = false;
  bool paused_ = false;
  unsigned long ignoreInputUntil_ = 0;

  int toolIdx_ = 0;  // 0=Feed, 1=Clean, 2=Filter, 3=Med, 4=Play, 5=Light, 6=Sleep, 7=Eggs, 8=Fresh
  bool lightOn_ = true;
  bool sleeping_ = false;

  // Main fish. Tankmates are fixed-species community groups (singles,
  // schools, or a bottom-schooling group) unlocked by tank rank.
  struct GroupRuntime {
    uint8_t species = fishpet::SpeciesUnset;
    uint8_t count = 0;
    fishpet::GroupKind kind = fishpet::GroupKind::Single;
    int x = 0;
    int y = 0;
    int vx = 0;
    int vy = 0;
    unsigned long bornMs = 0;
  };

  int fishX_ = 170;
  int fishY_ = 260;
  int fishVx_ = 10;
  int fishVy_ = 4;
  GroupRuntime groups_[fishpet::kMaxGroups];
  uint8_t groupCount_ = 0;
  struct RareActor {
    int x = 0;
    int y = 0;
    int vx = 0;
    int vy = 0;
  };
  RareActor rareActors_[fishpet::kRareFishCount];

  int shrimpX_ = 110;
  int shrimpVx_ = 5;
  int snailX_ = 260;
  int snailVx_ = 2;
  int bubbleY_ = 420;

  int animFrame_ = 0;
  int foodX_ = -1;
  int foodY_ = -1;
  int toyX_ = -1;
  int toyY_ = -1;
  int heartFrames_ = 0;
  int celebrateFrames_ = 0;
  int filterFrames_ = 0;
  uint8_t cleanFrames_ = 0;
  uint8_t pufferPuffFrames_ = 0;
  uint8_t pufferCooldown_ = 0;
  uint8_t hatchFrames_ = 0;
  uint8_t hatchSpecies_ = fishpet::SpeciesUnset;
  uint8_t rareRevealFrames_ = 0;
  uint8_t rareRevealItem_ = fishpet::RareUnset;
  OptionPopup tankMenu_;
  bool tankMenuHoldHandled_ = false;
  bool manualFullRefresh_ = false;
  bool showingTankInfo_ = false;
  bool showingBadges_ = false;
  bool showingRarePreview_ = false;
  uint8_t badgeCursor_ = 0;
  uint16_t badgePopupMask_ = 0;
  uint8_t badgePopupFrames_ = 0;
  fishpet::ReadingStatsSnapshot statsSnap_{};
  uint8_t eggProgressBooks_ = 0;
  uint8_t eggCadenceBooks_ = fishpet::kBooksPerMysteryEgg;
  bool eggsFull_ = false;

  std::string statusMsg_;
  unsigned long lastStepAt_ = 0;
  unsigned long lastInputAt_ = 0;
  unsigned long lastSyncAt_ = 0;
  unsigned long lastSaveAt_ = 0;
  unsigned long statusUntil_ = 0;

  GfxRenderer::Orientation prevOrientation_ = GfxRenderer::Portrait;

  void loadState();
  void saveStateNow();
  bool syncElapsed(bool notify);
  bool announceIfMilestone(uint8_t beforeGrowth, uint8_t beforeRank);
  void selectSpecies(int idx);
  void promptStartFresh();
  void resetTankToFresh();
  void hatchEgg();
  void drawHatchReveal(const fishpet::AquariumLayout& layout) const;
  void openSpecialBlindBox();
  void drawRareReveal(const fishpet::AquariumLayout& layout) const;
  void openTankMenu();
  void drawTankInfoOverlay(const fishpet::AquariumLayout& layout) const;
  void drawBadgesOverlay(const fishpet::AquariumLayout& layout) const;
  void drawBadgeUnlockPopup(const fishpet::AquariumLayout& layout) const;
  void refreshEggStatus(uint32_t completedBooks);
  void initRareActors(const fishpet::AquariumLayout& layout);
  void updateRareActors(const fishpet::AquariumLayout& layout, bool awake);
  void initActorsForLayout();
  void clampActorsToLayout();
  void updateActors();
  void initCommunity();
  void syncCommunityToRoster();
  void initGroup(GroupRuntime& group, const fishpet::RosterGroup& rosterGroup, uint8_t slot,
                 const fishpet::AquariumLayout& layout, unsigned long nowMs);
  void updateCommunity(const fishpet::AquariumLayout& layout, unsigned long nowMs, bool awake);
  void activateTool(int idx);
  std::string toolStatusWithXp(const fishpet::ToolResult& result) const;
  void drawBar(int x, int y, int w, const char* label, uint8_t val) const;
  void drawSpeciesChooser();
  void drawToolbar(const fishpet::AquariumLayout& layout);
  void presentFrame();
};
