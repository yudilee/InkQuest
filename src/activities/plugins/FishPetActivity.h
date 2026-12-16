#pragma once

#include <GfxRenderer.h>

#include <cstdint>
#include <string>

#include "FishPetLayout.h"
#include "FishPetState.h"
#include "activities/Activity.h"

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
  bool fullCleanOnce_ = false;

  int toolIdx_ = 0;  // 0=Feed, 1=Clean, 2=Filter, 3=Med, 4=Play, 5=Light, 6=Sleep
  bool lightOn_ = true;
  bool sleeping_ = false;

  // Main fish + companion fish (unlocked by tank rank).
  int fishX_ = 170;
  int fishY_ = 260;
  int fishVx_ = 10;
  int fishVy_ = 4;

  int fish2X_ = 300;  // Guppy, rank 2
  int fish2Y_ = 210;
  int fish2Vx_ = -8;
  int fish2Vy_ = 3;

  int fish3X_ = 230;  // Molly, rank 3
  int fish3Y_ = 360;
  int fish3Vx_ = 7;
  int fish3Vy_ = -3;

  int fish4X_ = 140;  // Pufferfish, rank 4
  int fish4Y_ = 310;
  int fish4Vx_ = 6;
  int fish4Vy_ = 2;

  int fish5X_ = 200;  // Catfish, rank 5 (bottom dweller)
  int fish5Vx_ = -5;

  int shrimpX_ = 110;
  int shrimpVx_ = 5;
  int snailX_ = 260;
  int snailVx_ = 2;
  int bubbleY_ = 420;

  int animFrame_ = 0;
  int fastRefreshes_ = 0;
  int foodX_ = -1;
  int foodY_ = -1;
  int toyX_ = -1;
  int toyY_ = -1;
  int heartFrames_ = 0;
  int celebrateFrames_ = 0;
  int filterFrames_ = 0;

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
  void initActorsForLayout();
  void clampActorsToLayout();
  void updateActors();
  void activateTool(int idx);
  std::string toolStatusWithXp(const fishpet::ToolResult& result) const;
  void drawBar(int x, int y, int w, const char* label, uint8_t val) const;
  void drawSpeciesChooser();
  void drawToolbar(const fishpet::AquariumLayout& layout);
  void presentFrame();
};
