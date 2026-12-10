#pragma once

#include <GfxRenderer.h>

#include <cstdint>
#include <string>

#include "activities/Activity.h"

class FishPetActivity final : public Activity {
 public:
  FishPetActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool skipLoopDelay() override { return false; }
  uint8_t inputPollDelayMs() const override { return 80; }

 private:
  struct PetState {
    uint8_t stage = 0;   // 0=Egg, 1=Fry, 2=Goldfish, 3=Guppy, 4=Betta, 5=Molly
    uint8_t hunger = 80; // 0..100
    uint8_t algae = 12;  // 0..100 (0 = sparkling clean)
    uint8_t happy = 85;  // 0..100
    uint8_t sick = 0;    // 0 or 1
    uint8_t waste = 0;   // 0..3 poop spots on sand
    uint8_t sleepScreen = 0;  // 1 = use Virtual Aquarium as device sleep screen
    uint32_t ageMinutes = 0;
    uint32_t carePoints = 0;
    uint64_t lastSavedSec = 0;
  };

  PetState pet_;
  int toolIdx_ = 0;  // 0=Feed, 1=Clean, 2=Filter, 3=Med, 4=Play, 5=Light, 6=Sleep
  int decorIdx_ = 0; // 0=Castle, 1=Chest, 2=Both
  bool lightOn_ = true;
  bool sleeping_ = false;

  // Main fish + companion fish (unlocked at Lvl 2+ and Lvl 3+)
  int fishX_ = 170;
  int fishY_ = 260;
  int fishVx_ = 10;
  int fishVy_ = 4;

  int fish2X_ = 300;
  int fish2Y_ = 210;
  int fish2Vx_ = -8;
  int fish2Vy_ = 3;

  int fish3X_ = 230;
  int fish3Y_ = 360;
  int fish3Vx_ = 7;
  int fish3Vy_ = -3;

  int fish4X_ = 140;  // Pufferfish (Lvl 4+)
  int fish4Y_ = 310;
  int fish4Vx_ = 6;
  int fish4Vy_ = 2;

  int fish5X_ = 200;  // Catfish bottom-dweller (Lvl 5+)
  int fish5Vx_ = -5;

  bool fullCleanOnce_ = false;
  bool paused_ = false;
  // Algae crew on seabed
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
  std::string statusMsg_;
  unsigned long lastStepAt_ = 0;
  unsigned long lastInputAt_ = 0;
  unsigned long lastMinuteAt_ = 0;
  unsigned long statusUntil_ = 0;
  GfxRenderer::Orientation prevOrientation_ = GfxRenderer::Portrait;

  void loadState();
  void saveState() const;
  void applyElapsed();
  void checkEvolution();
  int level() const;
  void activateTool(int idx);
  void drawMainFish(int cx, int cy, int dir, int frame) const;
  void drawBar(int x, int y, int w, const char* label, uint8_t val) const;
};
