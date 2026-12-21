#pragma once

namespace fishpet {

// One geometry source for the interactive tank and the sleep screen. The X3
// screen is 8px shorter than the X4, so the tank height follows the screen
// height instead of using a hard-coded 504px rectangle.
struct AquariumLayout {
  int screenW = 0;
  int screenH = 0;
  bool sleepScreen = false;

  int tankX = 16;
  int tankY = 70;
  int tankW = 448;
  int tankH = 504;

  int innerX = 22;
  int innerY = 76;
  int innerW = 436;
  int innerH = 492;

  int toolbarY = 76;
  int toolbarH = 46;

  int waterTop = 130;
  int sandTop = 514;
  int footerY = 534;
  int footerH = 34;

  int statsY = 586;
  int infoY = 646;
  int sleepWakeY = 664;
};

inline AquariumLayout computeAquariumLayout(int screenW, int screenH, bool sleepScreen) {
  AquariumLayout layout;
  layout.screenW = screenW;
  layout.screenH = screenH;
  layout.sleepScreen = sleepScreen;

  const int margin = 16;
  const int top = sleepScreen ? 80 : 78;
  const int bottomReserve = sleepScreen ? 160 : 230;
  layout.tankX = margin;
  layout.tankY = top;
  layout.tankW = screenW - margin * 2;
  layout.tankH = screenH - top - bottomReserve;
  if (layout.tankH < 240) layout.tankH = 240;

  layout.innerX = layout.tankX + 6;
  layout.innerY = layout.tankY + 6;
  layout.innerW = layout.tankW - 12;
  layout.innerH = layout.tankH - 12;

  layout.toolbarH = sleepScreen ? 0 : 46;
  layout.toolbarY = layout.tankY + 6;
  layout.footerH = 34;
  layout.waterTop = sleepScreen ? (layout.tankY + 24) : (layout.tankY + layout.toolbarH + 14);
  layout.sandTop = layout.tankY + layout.tankH - layout.footerH - (sleepScreen ? 30 : 26);
  layout.footerY = layout.tankY + layout.tankH - layout.footerH - 6;
  layout.statsY = layout.tankY + layout.tankH + 10;
  layout.infoY = layout.statsY + 56;
  layout.sleepWakeY = layout.tankY + layout.tankH + 24;
  return layout;
}

}  // namespace fishpet
