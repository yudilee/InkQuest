// VnReader2Activity.h - plays a ChoiceScript .vnpack (pack version 2).
//
// Text-focused ChoiceScript runtime with rich [b]/[i] typography, inline
// *stat_chart bars & 2-column stats, choicescript_stats overlay, 4-button
// 1-tap shortcuts (Menu / Next|Select / Stats|Log / Font), multi-slot saves,
// dialogue backlog, and persistent achievements.
#pragma once

#include <deque>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "activities/Activity.h"
#include "vn/VnSlotThumb.h"
#include "vn/v2/CsVm.h"
#include "vn/v2/HalSource2.h"
#include "vn/v2/VnPack2.h"

class VnReader2Activity final : public Activity {
 public:
  VnReader2Activity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string path)
      : Activity("VnReader2", renderer, mappedInput), path_(std::move(path)) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool isReaderActivity() const override { return true; }
  bool isBookReaderActivity() const override { return true; }
  bool canSnapshotForSleepOverlay() const override { return true; }
#ifdef SIMULATOR
  friend class VnReaderSmokeTest;
#endif
  std::string getCurrentBookPath() const override { return path_; }

 private:
  enum class UiMode : uint8_t {
    kStartMenu,
    kStory,
    kStats,
    kInGameMenu,
    kFontMenu,
    kSlotMenu,
    kBacklog,
    kAchievements,
    kInput,
  };

  struct StyledRun {
    uint32_t off = 0;
    uint16_t len = 0;
    uint8_t style = 0;  // 0=REG, 1=BOLD, 2=ITALIC, 3=BOLD_ITALIC
  };

  struct LayoutLine {
    uint16_t firstRun = 0;
    uint16_t runCount = 0;
    uint8_t gapBefore = 0;
  };

  bool openPack(std::string* err);
  bool startStory(std::string* err);
  bool initVm(std::string* err);
  bool resumeStory(const std::string& savFile, std::string* err);
  bool saveToFile(const std::string& savFile);
  bool saveNow();
  bool saveUsable(const std::string& savFile, std::string* sceneOut = nullptr);

  void openStartMenu();
  void openInGameMenu();
  void openFontMenu(UiMode returnTo);
  void openSlotMenu(UiMode returnTo);
  void openBacklog(UiMode returnTo);
  void openAchievements(UiMode returnTo);
  void returnFromOverlay();
  void paintSlotMenu();

  bool pumpStory(std::string* err);
  void applyScreen(bool autosave = true);
  void beginInput();
  bool finishInput();
  void moveInputCursor(int dRow, int dCol);
  void paintInput();
  void typeInputChar(char c);

  void layoutText(const std::string& text);
  void pushHistory(const std::string& text);
  void loadAchievements();
  void unlockAchievement(const std::string& rawId);

  void paint(bool full = false);
  void paintMessage(const std::string& title, const std::string& body);

  std::vector<std::string> wrapPlain(const std::string& text, int maxWidth, int fontId = -1,
                                     EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  std::string stripMarkup(const std::string& in) const;
  std::string storyTitle() const;
  int marginX() const;
  int contentTopY(bool withHeader = true) const;
  int contentBottomY() const;
  void drawChrome(const std::string& title, const std::string& rightTag = "") const;
  void drawButtonBar(const char* back, const char* confirm, const char* prev, const char* next);
  void drawScrollBar(int topY, int bottomY, size_t firstVis, size_t visCount, size_t total) const;
  int optionFontId() const;
  std::string optionDisplayText(size_t idx) const;
  bool useTwoColChoices() const;
  int optionsHeight() const;
  int chartHeight() const;
  int pendingImageHeight() const;
  int lineHeight() const;
  int lineGapPx() const;
  void logLine(const std::string& s);

  std::string path_;
  std::unique_ptr<vnp2::HalSource2> src_;
  std::unique_ptr<vnp2::Pack2> pack_;
  std::unique_ptr<vnp2::Vm> vm_;

  UiMode mode_ = UiMode::kStartMenu;
  UiMode returnMode_ = UiMode::kStory;

  // Current event / layout state.
  std::string sayText_;
  std::string layoutBuf_;
  std::vector<StyledRun> runs_;
  std::vector<LayoutLine> layoutLines_;
  std::vector<std::pair<int, int>> pageRanges_;
  std::vector<std::string> options_;
  std::vector<bool> selectable_;
  int page_ = 0;
  int pageCount_ = 1;
  int choiceIndex_ = 0;
  size_t choiceScroll_ = 0;
  size_t chartScroll_ = 0;
  bool chartHasMore_ = false;
  int savedPage_ = 0;  // restored when leaving Backlog/Achievements

  // Backlog & achievements.
  std::deque<std::string> history_;
  size_t historyBytes_ = 0;
  std::string lastRecordedSay_;
  std::string achPath_;
  std::vector<std::string> achievements_;

  // Display preferences (live-editable in Font & Display menu).
  uint8_t lineGapMode_ = 1;  // 0=Compact(1px), 1=Normal(3px), 2=Relaxed(6px)
  bool matchReaderFont_ = false;
  bool immersiveMode_ = false;

  std::string savPath_;
  bool haveSave_ = false;
  unsigned textRefreshes_ = 0;
  unsigned long inputReadyAt_ = 0;
  std::string toast_;

  // *input_text / *input_number editor.
  bool inputNumeric_ = false;
  bool inputShift_ = true;
  double inputValue_ = 0, inputMin_ = 0, inputMax_ = 100, inputStep_ = 1;
  std::string inputVar_, inputText_;
  int kbdRow_ = 0, kbdCol_ = 0;

  bool storyStarted_ = false;
  bool storyFinished_ = false;
  bool autoSkip_ = false;
  bool slotSaveMode_ = false;
  int confirmSlot_ = 0;
  unsigned long lastAutoSkipAt_ = 0;
  vnthumb::Thumb pendingThumb_;
  std::vector<vnthumb::Thumb> slotThumbs_;
};
