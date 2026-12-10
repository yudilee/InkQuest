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

 private:
  struct PetState {
    uint8_t stage = 0;        // 0=Egg, 1=Fry, 2=Juvenile, 3=Koi, 4=Betta
    uint8_t hunger = 80;      // 0..100
    uint8_t clean = 85;       // 0..100
    uint8_t happy = 80;       // 0..100
    uint32_t ageMinutes = 0;
    uint32_t carePoints = 0;
    uint64_t lastSavedSec = 0;
  };

  PetState pet_;
  uint8_t foodType_ = 0;  // 0=Pellets, 1=Bloodworms, 2=Vitamins
  int fishX_ = 220;
  int fishY_ = 240;
  int fishVx_ = 14;
  int fishVy_ = 5;
  int bubbleY_ = 360;
  int animFrame_ = 0;
  int fastRefreshes_ = 0;
  int foodX_ = -1;
  int foodY_ = -1;
  int toyX_ = -1;
  int toyY_ = -1;
  int heartFrames_ = 0;
  std::string statusMsg_;
  unsigned long lastStepAt_ = 0;
  unsigned long statusUntil_ = 0;
  GfxRenderer::Orientation prevOrientation_ = GfxRenderer::Portrait;

  void loadState();
  void saveState() const;
  void applyElapsed();
  void checkEvolution();
  void drawFish(int cx, int cy, int dir, int frame) const;
  void drawBar(int x, int y, int w, const char* label, uint8_t val) const;
};
