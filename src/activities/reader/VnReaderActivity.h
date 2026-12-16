#pragma once

#include <GfxRenderer.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "activities/Activity.h"
#include "vn/VnSlotThumb.h"
#include "vn/v1/VnHalSource.h"
#include "vn/v1/VnPack.h"
#include "vn/v1/VnVm.h"

class VnReaderActivity final : public Activity {
 public:
  VnReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string packPath);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool skipLoopDelay() override { return false; }
  bool isReaderActivity() const override { return true; }
  bool isBookReaderActivity() const override { return true; }
  bool canSnapshotForSleepOverlay() const override { return true; }
#ifdef SIMULATOR
  friend class VnReaderSmokeTest;
#endif
  std::string getCurrentBookPath() const override { return packPath_; }

 private:
  enum class UiMode : uint8_t { kStartMenu, kStory, kMenu, kSlotMenu, kBacklog, kFontMenu, kChapterMenu, kGallery };
  enum OverlayAction : uint8_t {
    kActContinue = 0,
    kActNewGame,
    kActSlots,
    kActChapters,
    kActBacklog,
    kActFont,
    kActGallery,
    kActQuickSave,
    kActAutoSkip,
    kActRestart,
    kActTitleScreen,
    kActExit,
    kActResume,
  };

  std::string packPath_;
  std::unique_ptr<vnp::HalSource> src_;
  std::unique_ptr<vnp::Pack> pack_;
  std::unique_ptr<vnp::VM> vm_;

  vnp::Event ev_{};
  std::string speaker_;
  std::string text_;
  std::vector<std::string> lines_;
  size_t page_ = 0;
  size_t linesPerPage_ = 4;

  int loadedAsset_ = -1;
  int paintedAsset_ = -2;
  int menuIndex_ = 0;
  bool finished_ = false;
  bool hideUi_ = false;
  bool grayEnabled_ = true;
  bool statusBar_ = false;
  bool autoSkip_ = false;
  bool slotSaveMode_ = false;
  unsigned long lastAutoSkipAt_ = 0;
  int textRefreshes_ = 0;
  int galleryIdx_ = 0;
  int paintedGalleryIdx_ = -2;
  vnthumb::Thumb pendingThumb_;
  std::vector<vnthumb::Thumb> slotThumbs_;
  bool storyStarted_ = false;
  bool paintedStartArt_ = false;

  UiMode mode_ = UiMode::kStartMenu;
  UiMode returnMode_ = UiMode::kStory;
  int overlayCursor_ = 0;
  std::vector<std::string> overlayItems_;
  std::vector<bool> overlaySelectable_;
  std::vector<uint8_t> overlayActions_;

  std::string history_;
  uint32_t lastHistoryPc_ = 0xFFFFFFFFu;
  std::vector<std::string> backlogLines_;
  size_t backlogPage_ = 0;
  size_t backlogPerPage_ = 12;

  std::string toast_;
  unsigned long toastUntil_ = 0;
  int confirmSlot_ = 0;
  unsigned long inputReadyAt_ = 0;
  GfxRenderer::Orientation prevOrientation_ = GfxRenderer::Portrait;

  std::string errMsg_;
  std::string logBuf_;

  std::string baseStem() const;
  std::string savePath() const;
  std::string slotPath(int slot) const;
  bool readSlotSnippet(int slot, std::string* snippetOut) const;
  bool hasAutoSave() const;
  bool saveToFile(const std::string& path);
  bool loadFromFile(const std::string& path, bool preservePage = true);
  void resetStory();
  void jumpToChapter(uint32_t pc);
  void advanceVm(bool resetPage = true);
  void wrapTextLines(const std::string& srcText, int fontId, int maxW, std::vector<std::string>& out) const;
  void layoutPages();
  void chooseItem(int visibleIdx);

  void openStartMenu();
  void openMainMenu();
  void openSlotMenu(UiMode returnTo);
  void openFontMenu(UiMode returnTo);
  void openBacklog(UiMode returnTo);
  void openChapterMenu(UiMode returnTo);
  void closeOverlayToStory();

  void drawButtonBar(const char* back, const char* confirm, const char* prev, const char* next);
  void clearHintStrip(int w, int h) const;
  void drawStoryBand();
  void paintStartMenu();
  void paintOverlayList(const char* title, const char* bBack, const char* bConfirm,
                        const char* bPrev, const char* bNext);
  void paintBacklog();
  void paintGallery();
  void paintSlotMenu();

  void logf(const char* fmt, ...);
  void flushLog();
};
