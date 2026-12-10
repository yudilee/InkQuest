// VnReader2Activity.cpp
#include "VnReader2Activity.h"

#include <HalStorage.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "Logging.h"
#include "RecentBooksStore.h"
#include "activities/plugins/FishPetReward.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
constexpr int kMarginY = 12;
constexpr int kColGap = 10;
constexpr int kBoxPadX = 10;
constexpr int kBoxPadY = 6;
constexpr int kBoxGap = 6;
constexpr int kBarHeight = 14;
constexpr int kMaxTextRefreshes = 6;
constexpr size_t kMaxHistoryBytes = 4096;
constexpr size_t kMaxAchievements = 128;
constexpr int kSlotCount = vnthumb::kSlotCount;
constexpr const char* kLogPath = "/vn.log";

constexpr int kKbdCols = 6;
constexpr int kKbdRows = 6;
constexpr char kKbd[kKbdRows][kKbdCols + 1] = {
    "abcdef", "ghijkl", "mnopqr", "stuvwx", "yz0123", "456789",
};
constexpr int kKbdActionCols = 5;

EpdFontFamily::Style styleFromMask(uint8_t mask) {
  switch (mask & 3u) {
    case 1: return EpdFontFamily::BOLD;
    case 2: return EpdFontFamily::ITALIC;
    case 3: return EpdFontFamily::BOLD_ITALIC;
    default: return EpdFontFamily::REGULAR;
  }
}

void fitImageBox(int srcW, int srcH, int maxW, int maxH, int& drawW, int& drawH) {
  drawW = std::max(1, srcW);
  drawH = std::max(1, srcH);
  if (drawW > maxW) {
    drawH = std::max(1, (drawH * maxW) / drawW);
    drawW = maxW;
  }
  if (drawH > maxH) {
    drawW = std::max(1, (drawW * maxH) / drawH);
    drawH = maxH;
  }
}

void drawScaledMonoImage(GfxRenderer& renderer, vnp2::Pack2& pack, uint32_t imgIdx,
                         const vnp2::ImageEntry& img, int imgX, int imgY, int drawW, int drawH) {
  std::string imgErr;
  const bool oneToOne = (drawW == int(img.w) && drawH == int(img.h));
  pack.decodeImageRows(
      imgIdx,
      [&](int rowY, const uint8_t* row, uint16_t) {
        if (rowY < 0 || rowY >= int(img.h)) return;
        const int dstY = oneToOne ? rowY : (rowY * drawH) / int(img.h);
        if (dstY < 0 || dstY >= drawH) return;
        for (int px = 0; px < int(img.w); ++px) {
          if ((row[px >> 3] & (0x80u >> (px & 7))) == 0) {
            const int dstX = oneToOne ? px : (px * drawW) / int(img.w);
            if (dstX >= 0 && dstX < drawW) {
              renderer.drawPixel(imgX + dstX, imgY + dstY, true);
            }
          }
        }
      },
      &imgErr);
}

std::string prettifyId(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  bool up = true;
  for (char c : raw) {
    if (c == '_' || c == '-') {
      out += ' ';
      up = true;
      continue;
    }
    out += up ? char(std::toupper(static_cast<unsigned char>(c))) : c;
    up = false;
  }
  return out;
}

std::string slotPathFor(const std::string& basePath, int slot) {
  char buf[16];
  snprintf(buf, sizeof(buf), ".s%d.sav", slot);
  return basePath + buf;
}

}  // namespace

void VnReader2Activity::onEnter() {
  Activity::onEnter();
  inputReadyAt_ = millis() + 600;
  std::string err;
  if (!openPack(&err)) {
    paintMessage("Cannot open story", err);
    return;
  }
  APP_STATE.openEpubPath = path_;
  APP_STATE.saveToFile();
  RECENT_BOOKS.addOrUpdateBook(path_, storyTitle(), "Interactive Fiction", "");
  RECENT_BOOKS.saveToFile();
  savPath_ = path_ + ".sav";
  achPath_ = path_ + ".ach";
  loadAchievements();
  haveSave_ = Storage.exists(savPath_.c_str()) && saveUsable(savPath_);
  openStartMenu();
  requestUpdate(true);
}

void VnReader2Activity::onExit() {
  if (storyStarted_) {
    fishpet::awardCare(2);
  }
  saveNow();
  vm_.reset();
  pack_.reset();
  src_.reset();
  Activity::onExit();
}

bool VnReader2Activity::openPack(std::string* err) {
  src_ = std::make_unique<vnp2::HalSource2>();
  if (!src_->open(path_)) {
    *err = "File not found: " + path_;
    return false;
  }
  pack_ = std::make_unique<vnp2::Pack2>();
  if (!pack_->open(*src_, err)) {
    *err = "Not a v2 pack: " + *err;
    return false;
  }
  return true;
}

bool VnReader2Activity::initVm(std::string* err) {
  (void)err;
  vnp2::Callbacks cb;
  cb.onUnsupported = [this](const std::string& kind, const std::string& arg) {
    static const char* kQuiet[] = {"comment", "title", "author", "scene_list", "sm_init",
                                   "sm_download", "temp_array", "looplimit"};
    for (const char* q : kQuiet) {
      if (kind == q) return;
    }
    if (kind == "achieve") {
      unlockAchievement(arg);
      return;
    }
    logLine("unsupported: " + kind + " " + arg);
  };
  vm_ = std::make_unique<vnp2::Vm>(*pack_, std::move(cb));
#ifdef ESP_PLATFORM
  vm_->setSeed(uint64_t(esp_random()) | 1u);
#else
  vm_->setSeed(uint64_t(std::time(nullptr)) | 1u);
#endif
  vm_->setInteractive(true);
  storyStarted_ = true;
  storyFinished_ = false;
  history_.clear();
  historyBytes_ = 0;
  lastRecordedSay_.clear();
  return true;
}

bool VnReader2Activity::startStory(std::string* err) {
  if (!initVm(err)) return false;
  if (!vm_->beginGame("startup", err)) {
    *err = vm_->lastError().empty() ? *err : vm_->lastError();
    return false;
  }
  mode_ = UiMode::kStory;
  return pumpStory(err);
}

bool VnReader2Activity::resumeStory(const std::string& savFile, std::string* err) {
  if (!initVm(err)) return false;
  HalFile f;
  if (!Storage.openFileForRead("VN", savFile, f)) {
    *err = "Save file unreadable";
    return false;
  }
  const bool ok = vm_->loadStateFrom(
      [&f](void* dst, size_t maxLen) -> size_t {
        const int got = f.read(dst, maxLen);
        return got > 0 ? size_t(got) : 0;
      },
      err);
  f.close();
  if (!ok) {
    *err = "Save does not fit this story: " + *err;
    return false;
  }
  mode_ = UiMode::kStory;
  if (vm_->hasPendingScreen()) {
    applyScreen(false);
    return true;
  }
  return pumpStory(err);
}

bool VnReader2Activity::saveToFile(const std::string& savFile) {
  if (!vm_ || !storyStarted_ || storyFinished_) return true;
  if (vm_->hasInput() || vm_->inStats()) return true;
  const std::string tmp = savFile + ".tmp";
  HalFile f;
  if (!Storage.openFileForWrite("VN", tmp, f)) return false;
  const bool ok = vm_->saveStateTo([&f](const void* data, size_t len) {
    return f.write(reinterpret_cast<const uint8_t*>(data), len) == len;
  });
  f.close();
  if (!ok) {
    Storage.remove(tmp.c_str());
    return false;
  }
  Storage.remove(savFile.c_str());
  return Storage.rename(tmp.c_str(), savFile.c_str());
}

bool VnReader2Activity::saveNow() { return saveToFile(savPath_); }

bool VnReader2Activity::saveUsable(const std::string& savFile, std::string* sceneOut) {
  HalFile f;
  if (!Storage.openFileForRead("VN", savFile, f)) return false;
  std::string err;
  const bool ok =
      pack_ && vnp2::Vm::readSaveMeta(
                   [&f](void* dst, size_t maxLen) -> size_t {
                     const int got = f.read(dst, maxLen);
                     return got > 0 ? size_t(got) : 0;
                   },
                   *pack_, sceneOut, &err);
  f.close();
  if (ok) return true;
  if (savFile == savPath_) {
    logLine("dropping save: " + err);
    Storage.remove(savFile.c_str());
  }
  return false;
}

void VnReader2Activity::loadAchievements() {
  achievements_.clear();
  HalFile f;
  if (!Storage.openFileForRead("VN", achPath_, f)) return;
  const uint64_t sz = f.fileSize64();
  if (sz == 0 || sz > 8192) {
    f.close();
    return;
  }
  std::string buf(size_t(sz), '\0');
  const int got = f.read(&buf[0], buf.size());
  f.close();
  if (got <= 0) return;
  buf.resize(size_t(got));
  size_t pos = 0;
  while (pos < buf.size() && achievements_.size() < kMaxAchievements) {
    size_t nl = buf.find('\n', pos);
    if (nl == std::string::npos) nl = buf.size();
    std::string line = buf.substr(pos, nl - pos);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (!line.empty()) achievements_.push_back(std::move(line));
    pos = nl + 1;
  }
}

void VnReader2Activity::unlockAchievement(const std::string& rawId) {
  const std::string pretty = prettifyId(rawId);
  const std::string label = pretty.empty() ? std::string("Achievement unlocked") : pretty;
  toast_ = "Achievement: " + label;
  for (const auto& a : achievements_) {
    if (a == label) return;
  }
  if (achievements_.size() >= kMaxAchievements) return;
  achievements_.push_back(label);
  HalFile f = Storage.open(achPath_.c_str(), O_WRONLY | O_CREAT | O_APPEND);
  if (!f) return;
  f.print(label.c_str());
  f.print("\n");
  f.close();
}

void VnReader2Activity::pushHistory(const std::string& text) {
  if (text.empty()) return;
  history_.push_back(text);
  historyBytes_ += text.size();
  while (historyBytes_ > kMaxHistoryBytes && history_.size() > 1) {
    historyBytes_ -= history_.front().size();
    history_.pop_front();
  }
}

void VnReader2Activity::openStartMenu() {
  mode_ = UiMode::kStartMenu;
  options_.clear();
  selectable_.clear();
  if (haveSave_) {
    options_.push_back("Continue where you left off");
    selectable_.push_back(true);
  }
  options_.push_back("Start from the beginning");
  selectable_.push_back(true);
  choiceIndex_ = 0;

  std::string head;
  if (pack_ && !pack_->author().empty()) head = "by " + pack_->author();
  sayText_ = head.empty() ? std::string("Choose how to begin.") : head;
  layoutText(sayText_);
  page_ = 0;
}

void VnReader2Activity::openInGameMenu() {
  vnthumb::capture(renderer, pendingThumb_);
  returnMode_ = UiMode::kStory;
  mode_ = UiMode::kInGameMenu;
  options_.clear();
  selectable_.clear();
  options_.push_back("Resume Story");
  selectable_.push_back(true);
  if (vm_ && vm_->hasStatsScene()) {
    options_.push_back("Show Stats");
    selectable_.push_back(true);
  }
  options_.push_back("Quick Save (Slot 1)");
  selectable_.push_back(true);
  options_.push_back(autoSkip_ ? "Auto-Skip: On" : "Auto-Skip: Off");
  selectable_.push_back(true);
  options_.push_back("Save / Load Slots");
  selectable_.push_back(true);
  options_.push_back("Dialogue Backlog");
  selectable_.push_back(true);
  options_.push_back("Font & Display");
  selectable_.push_back(true);
  options_.push_back("Achievements");
  selectable_.push_back(true);
  options_.push_back("Exit Story");
  selectable_.push_back(true);
  choiceIndex_ = 0;
  choiceScroll_ = 0;
  layoutText("");
  page_ = 0;
}

void VnReader2Activity::openFontMenu(UiMode returnTo) {
  returnMode_ = returnTo;
  mode_ = UiMode::kFontMenu;
  options_.clear();
  selectable_.clear();

  std::string fam = "Lexend Deca";
  if (SETTINGS.sdFontFamilyName[0] != '\0') {
    fam = std::string("SD: ") + SETTINGS.sdFontFamilyName;
  } else if (SETTINGS.fontFamily == CrossPointSettings::BITTER) {
    fam = "Bitter";
  }
  options_.push_back("Font: " + fam);
  selectable_.push_back(true);

  char szBuf[32];
  snprintf(szBuf, sizeof(szBuf), "Size: %u pt", unsigned(SETTINGS.readerFontPointSize));
  options_.push_back(szBuf);
  selectable_.push_back(true);

  static const char* kSpacingNames[] = {"Compact", "Normal", "Relaxed"};
  options_.push_back(std::string("Line Spacing: ") + kSpacingNames[lineGapMode_ % 3]);
  selectable_.push_back(true);

  options_.push_back(std::string("Option Text: ") + (matchReaderFont_ ? "Match Reader" : "Compact"));
  selectable_.push_back(true);

  options_.push_back(std::string("Immersive Mode: ") + (immersiveMode_ ? "On" : "Off"));
  selectable_.push_back(true);

  if (choiceIndex_ >= int(options_.size())) choiceIndex_ = 0;
  choiceScroll_ = 0;
  layoutText("");
  page_ = 0;
}

void VnReader2Activity::openSlotMenu(UiMode returnTo) {
  returnMode_ = returnTo;
  mode_ = UiMode::kSlotMenu;
  const bool canSave = vm_ && storyStarted_ && !storyFinished_ && !vm_->inStats() && !vm_->hasInput();
  slotSaveMode_ = (returnTo != UiMode::kStartMenu) && canSave;
  confirmSlot_ = 0;
  options_.clear();
  selectable_.clear();
  slotThumbs_.resize(kSlotCount);
  for (int s = 1; s <= kSlotCount; ++s) {
    const std::string sp = slotPathFor(path_, s);
    std::string scene;
    const bool ok = Storage.exists(sp.c_str()) && saveUsable(sp, &scene);
    std::string cardText;
    if (ok) {
      cardText = scene.empty() ? "Saved game" : ("Scene: " + scene);
      HalFile sf;
      if (Storage.openFileForRead("VN", sp + ".snip", sf)) {
        char sbuf[97];
        const int sg = sf.read(sbuf, 96);
        sf.close();
        if (sg > 0) {
          sbuf[sg] = '\0';
          cardText += "\n";
          cardText += sbuf;
        }
      }
    }
    options_.push_back(cardText);
    selectable_.push_back(slotSaveMode_ || ok);
    if (ok) {
      vnthumb::load(sp + ".thm", slotThumbs_[static_cast<size_t>(s - 1)]);
    } else {
      slotThumbs_[static_cast<size_t>(s - 1)] = vnthumb::Thumb{};
    }
  }
  choiceIndex_ = 0;
  if (!slotSaveMode_) {
    while (choiceIndex_ < int(selectable_.size()) && !selectable_[size_t(choiceIndex_)]) ++choiceIndex_;
  }
  if (choiceIndex_ >= int(options_.size())) choiceIndex_ = 0;
  choiceScroll_ = 0;
  layoutText("");
  page_ = 0;
}

void VnReader2Activity::openBacklog(UiMode returnTo) {
  returnMode_ = returnTo;
  savedPage_ = page_;
  mode_ = UiMode::kBacklog;
  options_.clear();
  selectable_.clear();
  std::string joined;
  for (const auto& entry : history_) {
    if (!joined.empty()) joined += "\n\n";
    joined += entry;
  }
  if (joined.empty()) joined = "No dialogue recorded yet.";
  layoutText(joined);
  page_ = std::max(0, pageCount_ - 1);
}

void VnReader2Activity::openAchievements(UiMode returnTo) {
  returnMode_ = returnTo;
  savedPage_ = page_;
  mode_ = UiMode::kAchievements;
  options_.clear();
  selectable_.clear();
  std::string txt;
  if (achievements_.empty()) {
    txt = "No achievements unlocked yet.";
  } else {
    for (size_t i = 0; i < achievements_.size(); ++i) {
      if (i) txt += "\n";
      txt += std::to_string(i + 1) + ". " + achievements_[i];
    }
  }
  layoutText(txt);
  page_ = 0;
}

void VnReader2Activity::returnFromOverlay() {
  const UiMode target = (returnMode_ == UiMode::kInGameMenu) ? UiMode::kInGameMenu : UiMode::kStory;
  if (target == UiMode::kInGameMenu) {
    openInGameMenu();
  } else {
    mode_ = vm_ && vm_->inStats() ? UiMode::kStats : UiMode::kStory;
    applyScreen(false);
    page_ = std::max(0, std::min(savedPage_, pageCount_ - 1));
  }
}

bool VnReader2Activity::pumpStory(std::string* err) {
  if (!vm_ || storyFinished_) return true;
  bool finished = false;
  std::string localErr;
  if (!vm_->advance(6000, &finished, &localErr)) {
    *err = vm_->lastError().empty() ? localErr : vm_->lastError();
    logLine("story error: " + *err);
    storyFinished_ = true;
    return false;
  }
  if (!vm_->inStats() && mode_ == UiMode::kStats) {
    // choicescript_stats finished / exited naturally back to the main story.
    mode_ = UiMode::kStory;
    applyScreen(false);
    return true;
  }
  if (finished) {
    storyFinished_ = true;
    sayText_ = vm_->screenText();
    if (sayText_.empty() && !vm_->hasChart()) sayText_ = "The story ends here.";
    options_.clear();
    selectable_.clear();
    chartScroll_ = 0;
    chartHasMore_ = false;
    layoutText(sayText_);
    page_ = 0;
    return true;
  }
  if (vm_->hasInput()) {
    beginInput();
    return true;
  }
  applyScreen();
  return true;
}

void VnReader2Activity::applyScreen(bool autosave) {
  options_ = vm_->hasChoices() ? vm_->choices() : std::vector<std::string>();
  selectable_ = vm_->hasChoices() ? vm_->choicesSelectable() : std::vector<bool>();
  sayText_ = vm_->screenText();
  if (!vm_->inStats() && !sayText_.empty() && sayText_ != lastRecordedSay_) {
    pushHistory(sayText_);
    lastRecordedSay_ = sayText_;
  }
  chartScroll_ = 0;
  chartHasMore_ = false;
  layoutText(sayText_);
  page_ = 0;
  if (!options_.empty()) {
    if (autosave && !vm_->inStats()) saveNow();
    choiceIndex_ = 0;
    while (choiceIndex_ < int(selectable_.size()) && !selectable_[size_t(choiceIndex_)]) {
      ++choiceIndex_;
    }
    if (choiceIndex_ >= int(options_.size())) choiceIndex_ = 0;
  }
}

void VnReader2Activity::beginInput() {
  const auto& req = vm_->input();
  mode_ = UiMode::kInput;
  inputNumeric_ = req.numeric;
  inputVar_ = req.varName;
  inputMin_ = req.min;
  inputMax_ = req.max;
  inputText_.clear();
  inputShift_ = true;
  inputValue_ = req.min;
  const double span = req.max - req.min;
  inputStep_ = span <= 20 ? 1 : std::max(1.0, std::round(span / 50.0));
  sayText_ = req.prompt;
  options_.clear();
  selectable_.clear();
  layoutText(sayText_);
  page_ = 0;
  kbdRow_ = 0;
  kbdCol_ = 0;
  requestUpdate(true);
}

bool VnReader2Activity::finishInput() {
  std::string err;
  const std::string value = inputNumeric_ ? std::to_string(long(std::llround(inputValue_))) : inputText_;
  mode_ = vm_->inStats() ? UiMode::kStats : UiMode::kStory;
  if (!vm_->submitInput(value, &err)) {
    paintMessage("Cannot continue", err);
    return false;
  }
  return pumpStory(&err);
}

void VnReader2Activity::moveInputCursor(int dRow, int dCol) {
  const int cols = kbdRow_ < kKbdRows ? kKbdCols : kKbdActionCols;
  if (dCol != 0) {
    kbdCol_ = (kbdCol_ + dCol + cols) % cols;
    return;
  }
  if (dRow == 0) return;
  if (kbdRow_ + dRow < 0 || kbdRow_ + dRow > kKbdRows) return;
  kbdRow_ += dRow;
  const int newCols = kbdRow_ < kKbdRows ? kKbdCols : kKbdActionCols;
  if (kbdCol_ >= newCols) kbdCol_ = newCols - 1;
}

void VnReader2Activity::typeInputChar(char c) {
  if (c == '\b') {
    if (!inputText_.empty()) inputText_.pop_back();
    if (inputText_.empty()) inputShift_ = true;
  } else if (c == ' ') {
    if (inputText_.size() < 40) inputText_ += ' ';
  } else if (inputText_.size() < 40) {
    if (inputShift_ && c >= 'a' && c <= 'z') {
      c = char(c - 'a' + 'A');
      inputShift_ = false;
    }
    inputText_ += c;
  }
}

void VnReader2Activity::paintInput() {
  const int fontId = SETTINGS.getReaderFontId();
  const int lh = lineHeight();
  const int screenW = renderer.getScreenWidth();
  const int mx = marginX();
  const int contentW = screenW - 2 * mx;

  renderer.clearScreen();
  drawChrome(storyTitle(), inputNumeric_ ? "Number" : "Text");

  int y = contentTopY();
  const int maxY = contentBottomY();
  for (size_t i = 0; i < layoutLines_.size() && y + lh <= maxY; ++i) {
    const auto& ln = layoutLines_[i];
    y += ln.gapBefore;
    int x = mx;
    for (uint16_t r = 0; r < ln.runCount; ++r) {
      const auto& run = runs_[size_t(ln.firstRun) + r];
      std::string piece(layoutBuf_, run.off, run.len);
      const auto st = styleFromMask(run.style);
      renderer.drawText(fontId, x, y, piece.c_str(), true, st);
      x += renderer.getTextWidth(fontId, piece.c_str(), st);
    }
    y += lh;
  }
  y += 10;

  if (inputNumeric_) {
    char val[32];
    snprintf(val, sizeof(val), "%ld", long(std::llround(inputValue_)));
    const int boxW = 180;
    const int boxH = lh + 2 * kBoxPadY;
    const int boxX = (screenW - boxW) / 2;
    renderer.drawRect(boxX, y, boxW, boxH, 1, true);
    const int w = renderer.getTextWidth(fontId, val, EpdFontFamily::BOLD);
    renderer.drawText(fontId, (screenW - w) / 2, y + kBoxPadY, val, true, EpdFontFamily::BOLD);
    y += boxH + 10;
    char range[64];
    snprintf(range, sizeof(range), "%ld .. %ld   step %ld", long(inputMin_), long(inputMax_),
             long(inputStep_));
    const int rw = renderer.getTextWidth(UI_10_FONT_ID, range);
    renderer.drawText(UI_10_FONT_ID, (screenW - rw) / 2, y, range, true);
    drawButtonBar("Menu", "OK", "Down", "Up");
  } else {
    std::string shown = inputText_ + "_";
    if (shown.size() > 26) shown = shown.substr(shown.size() - 26);
    const int boxH = lh + 2 * kBoxPadY;
    renderer.drawRect(mx, y, contentW, boxH, 1, true);
    renderer.drawText(fontId, mx + kBoxPadX, y + kBoxPadY, shown.c_str());
    y += boxH + 10;

    const int gridTop = y;
    const int cellW = contentW / kKbdCols;
    const int cellH = std::max(lh + 6, (maxY - gridTop) / 7);
    const int kbdLh = renderer.getLineHeight(UI_10_FONT_ID);
    for (int r = 0; r < kKbdRows; ++r) {
      for (int c = 0; c < kKbdCols; ++c) {
        char ch = kKbd[r][c];
        if (inputShift_ && ch >= 'a' && ch <= 'z') ch = char(ch - 'a' + 'A');
        const char lbl[2] = {ch, 0};
        const int x = mx + c * cellW;
        const int cy = gridTop + r * cellH;
        const bool sel = kbdRow_ == r && kbdCol_ == c;
        if (sel) renderer.fillRect(x + 2, cy + 2, cellW - 4, cellH - 4, true);
        else renderer.drawRect(x + 2, cy + 2, cellW - 4, cellH - 4, 1, true);
        const int tw = renderer.getTextWidth(UI_10_FONT_ID, lbl);
        renderer.drawText(UI_10_FONT_ID, x + (cellW - tw) / 2, cy + (cellH - kbdLh) / 2, lbl, !sel);
      }
    }
    const char* kActions[kKbdActionCols] = {inputShift_ ? "AA" : "aa", "<", "_", "CLR", "OK"};
    const int actW = contentW / kKbdActionCols;
    const int actY = gridTop + kKbdRows * cellH;
    for (int c = 0; c < kKbdActionCols; ++c) {
      const int x = mx + c * actW;
      const bool sel = kbdRow_ == kKbdRows && kbdCol_ == c;
      if (sel) renderer.fillRect(x + 2, actY + 2, actW - 4, cellH - 4, true);
      else renderer.drawRect(x + 2, actY + 2, actW - 4, cellH - 4, 1, true);
      const char* lbl = kActions[c];
      const int tw = renderer.getTextWidth(UI_10_FONT_ID, lbl);
      renderer.drawText(UI_10_FONT_ID, x + (actW - tw) / 2, actY + (cellH - kbdLh) / 2, lbl, !sel);
    }
    drawButtonBar("Menu", "Type", "Left", "Right");
  }

  renderer.displayBuffer(HalDisplay::HALF_REFRESH);
  textRefreshes_ = 0;
}

void VnReader2Activity::loop() {
  using B = MappedInputManager::Button;
  if (millis() < inputReadyAt_) return;

  if (!pack_ || !storyStarted_) {
    if (mode_ == UiMode::kStartMenu) {
      // handled below
    } else {
      if (mappedInput.wasReleased(B::Back) || mappedInput.wasReleased(B::Confirm)) finish();
      return;
    }
  }

  // ---- Input Editor (*input_text / *input_number) -------------------------
  if (mode_ == UiMode::kInput) {
    if (mappedInput.wasReleased(B::Back)) {
      finish();
      return;
    }
    if (inputNumeric_) {
      if (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::Right) ||
          mappedInput.wasReleased(B::PageForward)) {
        inputValue_ = std::min(inputMax_, inputValue_ + inputStep_);
        requestUpdate();
      } else if (mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::Left) ||
                 mappedInput.wasReleased(B::PageBack)) {
        inputValue_ = std::max(inputMin_, inputValue_ - inputStep_);
        requestUpdate();
      } else if (mappedInput.wasReleased(B::Confirm)) {
        finishInput();
        requestUpdate(true);
      }
      return;
    }
    if (mappedInput.wasReleased(B::Down)) { moveInputCursor(1, 0); requestUpdate(); return; }
    if (mappedInput.wasReleased(B::Up)) { moveInputCursor(-1, 0); requestUpdate(); return; }
    if (mappedInput.wasReleased(B::Right)) { moveInputCursor(0, 1); requestUpdate(); return; }
    if (mappedInput.wasReleased(B::Left)) { moveInputCursor(0, -1); requestUpdate(); return; }
    if (mappedInput.wasReleased(B::Confirm)) {
      if (kbdRow_ < kKbdRows) {
        typeInputChar(kKbd[kbdRow_][kbdCol_]);
        requestUpdate();
      } else if (kbdCol_ == 0) {
        inputShift_ = !inputShift_;
        requestUpdate();
      } else if (kbdCol_ == 1) {
        typeInputChar('\b');
        requestUpdate();
      } else if (kbdCol_ == 2) {
        typeInputChar(' ');
        requestUpdate();
      } else if (kbdCol_ == 3) {
        inputText_.clear();
        inputShift_ = true;
        requestUpdate();
      } else {
        finishInput();
        requestUpdate(true);
      }
    }
    return;
  }

  // ---- Start Menu ---------------------------------------------------------
  if (mode_ == UiMode::kStartMenu) {
    if (mappedInput.wasReleased(B::Back)) {
      finish();
      return;
    }
    const bool down = mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::Right) ||
                      mappedInput.wasReleased(B::PageForward);
    const bool up = mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::Left) ||
                    mappedInput.wasReleased(B::PageBack);
    if ((down || up) && options_.size() > 1) {
      const int n = int(options_.size());
      choiceIndex_ = (choiceIndex_ + (down ? 1 : n - 1)) % n;
      requestUpdate();
      return;
    }
    if (mappedInput.wasReleased(B::Confirm)) {
      const bool resume = haveSave_ && choiceIndex_ == 0;
      options_.clear();
      selectable_.clear();
      std::string err;
      if (resume && !resumeStory(savPath_, &err)) {
        logLine("resume failed: " + err);
        Storage.remove(savPath_.c_str());
        if (!startStory(&err)) {
          paintMessage("Cannot start story", err);
          return;
        }
      } else if (!resume) {
        Storage.remove(savPath_.c_str());
        if (!startStory(&err)) {
          paintMessage("Cannot start story", err);
          return;
        }
      }
      requestUpdate(true);
    }
    return;
  }

  // ---- Backlog / Achievements (scrollable text overlays) ------------------
  if (mode_ == UiMode::kBacklog || mode_ == UiMode::kAchievements) {
    if (mappedInput.wasReleased(B::Back) || mappedInput.wasReleased(B::Confirm)) {
      returnFromOverlay();
      requestUpdate(true);
      return;
    }
    const bool down = mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::Right) ||
                      mappedInput.wasReleased(B::PageForward);
    const bool up = mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::Left) ||
                    mappedInput.wasReleased(B::PageBack);
    if (down && page_ + 1 < pageCount_) {
      ++page_;
      requestUpdate();
    } else if (up && page_ > 0) {
      --page_;
      requestUpdate();
    }
    return;
  }

  // ---- Overlay Menus (In-Game Menu, Font Panel, Save/Load Slots) ----------
  if (mode_ == UiMode::kInGameMenu || mode_ == UiMode::kFontMenu || mode_ == UiMode::kSlotMenu) {
    if (mappedInput.wasReleased(B::Back)) {
      slotThumbs_.clear();
      slotThumbs_.shrink_to_fit();
      if (mode_ == UiMode::kInGameMenu) {
        mode_ = UiMode::kStory;
        applyScreen(false);
      } else {
        returnFromOverlay();
      }
      requestUpdate(true);
      return;
    }
    const bool canSave = vm_ && storyStarted_ && !storyFinished_ && !vm_->inStats() && !vm_->hasInput();
    if (mode_ == UiMode::kSlotMenu && returnMode_ != UiMode::kStartMenu && canSave &&
        mappedInput.wasReleased(B::Left)) {
      slotSaveMode_ = !slotSaveMode_;
      confirmSlot_ = 0;
      for (size_t i = 0; i < options_.size(); ++i) {
        selectable_[i] = slotSaveMode_ || !options_[i].empty();
      }
      requestUpdate(true);
      return;
    }
    if (mode_ == UiMode::kSlotMenu && !options_.empty() &&
        (mappedInput.wasReleased(B::PageBack) || mappedInput.wasReleased(B::PageForward))) {
      const int n = int(options_.size());
      const int step = mappedInput.wasReleased(B::PageForward) ? 3 : (n - 3);
      confirmSlot_ = 0;
      choiceIndex_ = (choiceIndex_ + step) % n;
      requestUpdate(true);
      return;
    }
    const bool down = mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::Right) ||
                      (mode_ != UiMode::kSlotMenu && mappedInput.wasReleased(B::PageForward));
    const bool up = mappedInput.wasReleased(B::Up) ||
                    (mode_ != UiMode::kSlotMenu && mappedInput.wasReleased(B::Left)) ||
                    (mode_ != UiMode::kSlotMenu && mappedInput.wasReleased(B::PageBack));
    if ((down || up) && !options_.empty()) {
      confirmSlot_ = 0;
      const int n = int(options_.size());
      int idx = choiceIndex_;
      for (int step = 0; step < n; ++step) {
        idx = (idx + (down ? 1 : n - 1)) % n;
        if (idx < int(selectable_.size()) && selectable_[size_t(idx)]) break;
      }
      choiceIndex_ = idx;
      requestUpdate();
      return;
    }
    if (mappedInput.wasReleased(B::Confirm)) {
      if (mode_ == UiMode::kInGameMenu) {
        const std::string picked = choiceIndex_ < int(options_.size()) ? options_[size_t(choiceIndex_)] : "";
        if (picked == "Resume Story") {
          mode_ = UiMode::kStory;
          applyScreen(false);
          requestUpdate(true);
        } else if (picked == "Show Stats") {
          savedPage_ = page_;
          std::string err;
          if (!vm_->enterStats(&err)) {
            toast_ = "No stats screen";
            mode_ = UiMode::kStory;
            applyScreen(false);
          } else {
            mode_ = UiMode::kStats;
            if (!pumpStory(&err)) paintMessage("Stats error", err);
          }
          requestUpdate(true);
        } else if (picked == "Quick Save (Slot 1)") {
          const std::string sp = slotPathFor(path_, 1);
          const bool ok = saveToFile(sp);
          if (ok) {
            vnthumb::save(sp + ".thm", pendingThumb_);
            std::string sn = stripMarkup(sayText_);
            for (char& ch : sn) {
              if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
            }
            if (sn.size() > 96) sn.resize(96);
            HalFile sf;
            if (Storage.openFileForWrite("VN", sp + ".snip", sf)) {
              sf.write(reinterpret_cast<const uint8_t*>(sn.data()), sn.size());
              sf.close();
            }
          }
          toast_ = ok ? "Quick Saved Slot 1" : "Save failed";
          mode_ = UiMode::kStory;
          applyScreen(false);
          requestUpdate(true);
        } else if (picked.rfind("Auto-Skip:", 0) == 0) {
          autoSkip_ = !autoSkip_;
          lastAutoSkipAt_ = millis();
          mode_ = UiMode::kStory;
          applyScreen(false);
          requestUpdate(true);
        } else if (picked == "Save / Load Slots") {
          openSlotMenu(UiMode::kInGameMenu);
          requestUpdate(true);
        } else if (picked == "Dialogue Backlog") {
          openBacklog(UiMode::kInGameMenu);
          requestUpdate(true);
        } else if (picked == "Font & Display") {
          openFontMenu(UiMode::kInGameMenu);
          requestUpdate(true);
        } else if (picked == "Achievements") {
          openAchievements(UiMode::kInGameMenu);
          requestUpdate(true);
        } else if (picked == "Exit Story") {
          finish();
        }
        return;
      }
      if (mode_ == UiMode::kFontMenu) {
        if (choiceIndex_ == 0) {
          SETTINGS.fontFamily = (SETTINGS.fontFamily + 1) % CrossPointSettings::FONT_FAMILY_COUNT;
          SETTINGS.sdFontFamilyName[0] = '\0';
          SETTINGS.saveToFile();
        } else if (choiceIndex_ == 1) {
          SETTINGS.changeReaderFontSize(true, FontSizeStepMode::Wrap);
          SETTINGS.saveToFile();
        } else if (choiceIndex_ == 2) {
          lineGapMode_ = uint8_t((lineGapMode_ + 1) % 3);
        } else if (choiceIndex_ == 3) {
          matchReaderFont_ = !matchReaderFont_;
        } else if (choiceIndex_ == 4) {
          immersiveMode_ = !immersiveMode_;
        }
        const int keep = choiceIndex_;
        openFontMenu(returnMode_);
        choiceIndex_ = keep;
        requestUpdate(true);
        return;
      }
      if (mode_ == UiMode::kSlotMenu) {
        if (choiceIndex_ >= int(selectable_.size()) || !selectable_[size_t(choiceIndex_)]) return;
        const int slot = choiceIndex_ + 1;
        const std::string sp = slotPathFor(path_, slot);
        if (slotSaveMode_) {
          const bool hasExisting = choiceIndex_ < int(options_.size()) && !options_[size_t(choiceIndex_)].empty();
          if (hasExisting && confirmSlot_ != slot) {
            confirmSlot_ = slot;
            requestUpdate(true);
            return;
          }
          confirmSlot_ = 0;
          const bool ok = saveToFile(sp);
          if (ok) {
            vnthumb::save(sp + ".thm", pendingThumb_);
            std::string sn = stripMarkup(sayText_);
            for (char& ch : sn) {
              if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
            }
            if (sn.size() > 96) sn.resize(96);
            HalFile sf;
            if (Storage.openFileForWrite("VN", sp + ".snip", sf)) {
              sf.write(reinterpret_cast<const uint8_t*>(sn.data()), sn.size());
              sf.close();
            }
          }
          toast_ = ok ? ("Saved Slot " + std::to_string(slot)) : "Save failed";
          slotThumbs_.clear();
          slotThumbs_.shrink_to_fit();
          mode_ = UiMode::kStory;
          applyScreen(false);
          requestUpdate(true);
        } else {
          std::string err;
          slotThumbs_.clear();
          slotThumbs_.shrink_to_fit();
          if (!resumeStory(sp, &err)) {
            toast_ = "Load failed";
            openSlotMenu(returnMode_);
          } else {
            toast_ = "Loaded Slot " + std::to_string(slot);
          }
          requestUpdate(true);
        }
        return;
      }
    }
    return;
  }

  // ---- Stats Overlay (choicescript_stats) ---------------------------------
  if (mode_ == UiMode::kStats) {
    if (mappedInput.wasReleased(B::Back)) {
      vm_->exitStats();
      mode_ = UiMode::kStory;
      applyScreen(false);
      page_ = std::max(0, std::min(savedPage_, pageCount_ - 1));
      requestUpdate(true);
      return;
    }
    const bool down = mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::Right) ||
                      mappedInput.wasReleased(B::PageForward);
    const bool up = mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::Left) ||
                    mappedInput.wasReleased(B::PageBack);
    if (page_ + 1 < pageCount_) {
      if (mappedInput.wasReleased(B::Confirm) || down) {
        ++page_;
        requestUpdate();
      } else if (up && page_ > 0) {
        --page_;
        requestUpdate();
      }
      return;
    }
    if (!options_.empty()) {
      if (down || up) {
        const int n = int(options_.size());
        int idx = choiceIndex_;
        for (int step = 0; step < n; ++step) {
          idx = (idx + (down ? 1 : n - 1)) % n;
          if (idx < int(selectable_.size()) && selectable_[size_t(idx)]) break;
        }
        choiceIndex_ = idx;
        requestUpdate();
        return;
      }
      if (mappedInput.wasReleased(B::Confirm)) {
        if (choiceIndex_ >= int(selectable_.size()) || !selectable_[size_t(choiceIndex_)]) return;
        std::string err;
        if (!vm_->pickOption(uint32_t(choiceIndex_), &err)) {
          vm_->exitStats();
          mode_ = UiMode::kStory;
          applyScreen(false);
          requestUpdate(true);
          return;
        }
        options_.clear();
        selectable_.clear();
        page_ = 0;
        if (!pumpStory(&err)) {
          vm_->exitStats();
          mode_ = UiMode::kStory;
          applyScreen(false);
        }
        requestUpdate(true);
      }
      return;
    }
    if (down && chartHasMore_) {
      ++chartScroll_;
      requestUpdate();
      return;
    }
    if (up && chartScroll_ > 0) {
      --chartScroll_;
      requestUpdate();
      return;
    }
    if (mappedInput.wasReleased(B::Confirm)) {
      vm_->clearScreenText();
      std::string err;
      if (!pumpStory(&err)) {
        vm_->exitStats();
        mode_ = UiMode::kStory;
        applyScreen(false);
      }
      requestUpdate(true);
    }
    return;
  }

  // ---- Auto-Skip (Fast-Forward) -------------------------------------------
  if (autoSkip_) {
    const bool atChoice = !options_.empty() && (page_ + 1 >= pageCount_);
    if (storyFinished_ || atChoice || (vm_ && vm_->hasInput())) {
      autoSkip_ = false;
    } else if (mappedInput.wasReleased(B::Back) || mappedInput.wasReleased(B::Left) ||
               mappedInput.wasReleased(B::Right) || mappedInput.wasReleased(B::Up) ||
               mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageBack) ||
               mappedInput.wasReleased(B::PageForward) || mappedInput.wasReleased(B::Confirm)) {
      autoSkip_ = false;
      requestUpdate();
      return;
    } else if (millis() - lastAutoSkipAt_ >= 1200) {
      lastAutoSkipAt_ = millis();
      if (page_ + 1 < pageCount_) {
        ++page_;
        requestUpdate();
      } else {
        std::string err;
        if (!pumpStory(&err)) {
          logLine("step failed: " + err);
          storyFinished_ = true;
          autoSkip_ = false;
        } else {
          applyScreen();
        }
        requestUpdate(true);
      }
      return;
    }
  }

  // ---- Main Gameplay (kStory): 4 Front Buttons = 1-Tap Shortcuts! ---------
  if (mappedInput.wasReleased(B::Back)) {
    savedPage_ = page_;
    openInGameMenu();
    requestUpdate(true);
    return;
  }
  if (mappedInput.wasReleased(B::Left)) {
    savedPage_ = page_;
    if (vm_ && vm_->hasStatsScene()) {
      std::string err;
      if (vm_->enterStats(&err)) {
        mode_ = UiMode::kStats;
        if (!pumpStory(&err)) {
          vm_->exitStats();
          mode_ = UiMode::kStory;
          applyScreen(false);
          toast_ = "Stats error";
        }
      } else {
        toast_ = "No stats scene";
      }
    } else {
      openBacklog(UiMode::kStory);
    }
    requestUpdate(true);
    return;
  }
  if (mappedInput.wasReleased(B::Right)) {
    savedPage_ = page_;
    openFontMenu(UiMode::kStory);
    requestUpdate(true);
    return;
  }

  if (storyFinished_) {
    if (mappedInput.wasReleased(B::Confirm)) finish();
    return;
  }

  // Side Up / Down navigate pages and choices.
  const bool sideDown = mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageForward);
  const bool sideUp = mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack);

  if (!options_.empty()) {
    if (page_ + 1 < pageCount_) {
      if (mappedInput.wasReleased(B::Confirm) || sideDown) {
        ++page_;
        requestUpdate();
      } else if (sideUp && page_ > 0) {
        --page_;
        requestUpdate();
      }
      return;
    }
    if (sideDown || sideUp) {
      const int n = int(options_.size());
      int idx = choiceIndex_;
      for (int step = 0; step < n; ++step) {
        idx = (idx + (sideDown ? 1 : n - 1)) % n;
        if (idx < int(selectable_.size()) && selectable_[size_t(idx)]) break;
      }
      choiceIndex_ = idx;
      requestUpdate();
      return;
    }
    if (mappedInput.wasReleased(B::Confirm)) {
      if (choiceIndex_ >= int(selectable_.size()) || !selectable_[size_t(choiceIndex_)]) return;
      if (choiceIndex_ < int(options_.size())) {
        pushHistory("» " + stripMarkup(options_[size_t(choiceIndex_)]));
      }
      std::string err;
      if (!vm_->pickOption(uint32_t(choiceIndex_), &err)) {
        logLine("pick failed: " + err);
        storyFinished_ = true;
        paintMessage("Story error", err);
        return;
      }
      vm_->clearScreenText();
      options_.clear();
      selectable_.clear();
      page_ = 0;
      if (!pumpStory(&err)) paintMessage("Story error", err);
      requestUpdate();
    }
    return;
  }

  // Pure narration / chart screen.
  if (page_ + 1 < pageCount_) {
    if (mappedInput.wasReleased(B::Confirm) || sideDown) {
      ++page_;
      requestUpdate();
    } else if (sideUp && page_ > 0) {
      --page_;
      requestUpdate();
    }
    return;
  }
  if (vm_ && vm_->hasChart()) {
    if (sideDown && chartHasMore_) {
      ++chartScroll_;
      requestUpdate();
      return;
    }
    if (sideUp && chartScroll_ > 0) {
      --chartScroll_;
      requestUpdate();
      return;
    }
  }
  if (mappedInput.wasReleased(B::Confirm) || sideDown) {
    vm_->clearScreenText();
    std::string err;
    if (!pumpStory(&err)) paintMessage("Story error", err);
    requestUpdate();
  } else if (sideUp && page_ > 0) {
    --page_;
    requestUpdate();
  }
}

void VnReader2Activity::render(RenderLock&&) {
  if (mode_ == UiMode::kInput) {
    paintInput();
    return;
  }
  if (!storyStarted_ && mode_ != UiMode::kStartMenu) return;
  paint();
}

int VnReader2Activity::marginX() const {
  return std::clamp<int>(10 + int(SETTINGS.screenMarginHorizontal) * 2, 12, 32);
}

int VnReader2Activity::lineGapPx() const {
  switch (lineGapMode_ % 3) {
    case 0: return 1;
    case 2: return 6;
    default: return 3;
  }
}

int VnReader2Activity::lineHeight() const {
  return renderer.getLineHeight(SETTINGS.getReaderFontId()) + lineGapPx();
}

std::string VnReader2Activity::stripMarkup(const std::string& in) const {
  static const char* kTags[] = {"[b]",    "[/b]",   "[i]",   "[/i]",  "[u]",     "[/u]",
                                "[center]", "[/center]", "[br]", "[b1]", "[i1]", "[/i1]"};
  std::string out;
  out.reserve(in.size());
  size_t i = 0;
  while (i < in.size()) {
    if (in[i] == '[') {
      bool cut = false;
      for (const char* tag : kTags) {
        const size_t n = std::strlen(tag);
        if (in.compare(i, n, tag) == 0) { i += n; cut = true; break; }
      }
      if (cut) continue;
    }
    out += in[i++];
  }
  return out;
}

std::string VnReader2Activity::storyTitle() const {
  if (pack_ && !pack_->title().empty()) return pack_->title();
  size_t slash = path_.find_last_of('/');
  std::string name = slash == std::string::npos ? path_ : path_.substr(slash + 1);
  const size_t dot = name.rfind('.');
  if (dot != std::string::npos) name.resize(dot);
  for (char& c : name) {
    if (c == '_' || c == '-') c = ' ';
  }
  return name.empty() ? std::string("Story") : name;
}

int VnReader2Activity::contentTopY(bool withHeader) const {
  const int statusBottom =
      UITheme::getTopStatusBarY(renderer) + UITheme::getDisplayStatusBarTextHeight(renderer);
  if (!withHeader) return statusBottom + 8;
  const int titleY = statusBottom + 6;
  const int titleH = renderer.getLineHeight(UI_12_FONT_ID);
  return titleY + titleH + 12;
}

int VnReader2Activity::contentBottomY() const {
  const int reserve = UITheme::getButtonHintsReserve(renderer);
  return renderer.getScreenHeight() - (reserve > 0 ? reserve : 40) - 8;
}

void VnReader2Activity::drawChrome(const std::string& title, const std::string& rightTag) const {
  GUI.drawDisplayStatusBar(renderer, UITheme::getHeaderRect(renderer, 0).y);
  const int screenW = renderer.getScreenWidth();
  const int mx = marginX();
  const int statusBottom =
      UITheme::getTopStatusBarY(renderer) + UITheme::getDisplayStatusBarTextHeight(renderer);
  const int titleY = statusBottom + 6;
  const int titleH = renderer.getLineHeight(UI_12_FONT_ID);

  int rightW = 0;
  if (!rightTag.empty()) {
    rightW = renderer.getTextWidth(SMALL_FONT_ID, rightTag.c_str());
    const int tagY = titleY + std::max(0, (titleH - renderer.getLineHeight(SMALL_FONT_ID)) / 2);
    renderer.drawText(SMALL_FONT_ID, screenW - mx - rightW, tagY, rightTag.c_str(), true);
    rightW += 10;
  }

  const int maxTitleW = std::max(40, screenW - 2 * mx - rightW);
  const std::string shownTitle =
      renderer.truncatedText(UI_12_FONT_ID, title.c_str(), maxTitleW, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, mx, titleY, shownTitle.c_str(), true, EpdFontFamily::BOLD);

  const int dividerY = titleY + titleH + 4;
  renderer.drawLine(mx, dividerY, screenW - mx, dividerY, 2, true);
}

void VnReader2Activity::drawButtonBar(const char* back, const char* confirm, const char* prev,
                                      const char* next) {
  const auto labels = mappedInput.mapLabels(
      back && *back ? mappedInput.withBackArrow(back) : MappedInputManager::Label(""),
      confirm ? confirm : "", prev ? prev : "", next ? next : "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void VnReader2Activity::drawScrollBar(int topY, int bottomY, size_t firstVis, size_t visCount,
                                      size_t total) const {
  if (total == 0 || visCount >= total) return;
  const int trackH = bottomY - topY;
  if (trackH < 16) return;
  const int x = renderer.getScreenWidth() - 6;
  renderer.drawRect(x, topY, 3, trackH, 1, true);
  const int thumbH = std::max(10, int(trackH * visCount / total));
  const int maxTop = trackH - thumbH;
  const size_t maxFirst = total - visCount;
  const int thumbY = topY + (maxFirst > 0 ? int(maxTop * firstVis / maxFirst) : 0);
  renderer.fillRect(x, thumbY, 3, thumbH, true);
}

int VnReader2Activity::optionFontId() const {
  return matchReaderFont_ ? SETTINGS.getReaderFontId() : UI_10_FONT_ID;
}

std::string VnReader2Activity::optionDisplayText(size_t idx) const {
  const bool usable = idx < selectable_.size() ? selectable_[idx] : true;
  return (usable ? "" : "[x] ") + stripMarkup(options_[idx]);
}

bool VnReader2Activity::useTwoColChoices() const {
  if (mode_ != UiMode::kStory && mode_ != UiMode::kStats) return false;
  if (options_.size() < 2) return false;
  const int optFont = optionFontId();
  const int contentW = renderer.getScreenWidth() - 2 * marginX();
  const int halfTextW = (contentW - kColGap) / 2 - 2 * kBoxPadX;
  for (size_t i = 0; i < options_.size(); ++i) {
    const std::string txt = optionDisplayText(i);
    if (txt.find('\n') != std::string::npos) return false;
    if (renderer.getTextWidth(optFont, txt.c_str(), EpdFontFamily::BOLD) > halfTextW) {
      return false;
    }
  }
  return true;
}

std::vector<std::string> VnReader2Activity::wrapPlain(const std::string& text, int maxWidth, int fontId,
                                                      EpdFontFamily::Style style) const {
  std::vector<std::string> out;
  std::string line;
  if (fontId < 0) fontId = SETTINGS.getReaderFontId();
  size_t i = 0;
  while (i <= text.size()) {
    size_t j = text.find(' ', i);
    if (j == std::string::npos) j = text.size();
    const std::string word = text.substr(i, j - i);
    const std::string candidate = line.empty() ? word : line + " " + word;
    if (renderer.getTextWidth(fontId, candidate.c_str(), style) > maxWidth && !line.empty()) {
      out.push_back(line);
      line = word;
    } else {
      line = candidate;
    }
    if (j == text.size()) break;
    i = j + 1;
  }
  if (!line.empty()) out.push_back(line);
  if (out.empty()) out.push_back("");
  return out;
}

int VnReader2Activity::optionsHeight() const {
  if (options_.empty()) return 0;
  const int optFont = optionFontId();
  const int optLh = renderer.getLineHeight(optFont) + 2;
  if (useTwoColChoices()) {
    const int rows = int((options_.size() + 1) / 2);
    const int rowH = optLh + 2 * kBoxPadY;
    return rows * rowH + std::max(0, rows - 1) * kBoxGap;
  }
  const int width = renderer.getScreenWidth() - 2 * marginX() - 2 * kBoxPadX;
  int h = 0;
  for (size_t i = 0; i < options_.size(); ++i) {
    const int lines = int(wrapPlain(optionDisplayText(i), width, optFont, EpdFontFamily::BOLD).size());
    h += lines * optLh + 2 * kBoxPadY + kBoxGap;
  }
  return std::max(0, h - kBoxGap);
}

int VnReader2Activity::chartHeight() const {
  if (!vm_ || vm_->chart().empty()) return 0;
  if (mode_ != UiMode::kStory && mode_ != UiMode::kStats) return 0;
  const int statFont = optionFontId();
  const int statLh = renderer.getLineHeight(statFont) + 3;
  const int contentW = renderer.getScreenWidth() - 2 * marginX();
  const int halfW = (contentW - kColGap) / 2;
  const auto& entries = vm_->chart();
  int h = 0;
  for (size_t i = 0; i < entries.size(); ++i) {
    const auto& e = entries[i];
    if (e.kind == vnp2::Vm::ChartEntry::kPercent || e.kind == vnp2::Vm::ChartEntry::kOpposed) {
      h += statLh + 2 + kBarHeight + 10;
    } else if (e.kind == vnp2::Vm::ChartEntry::kBanner) {
      vnp2::ImageEntry img;
      if (pack_ && e.imageIdx >= 0 && pack_->imageAt(static_cast<uint32_t>(e.imageIdx), &img)) {
        int drawW = 0, drawH = 0;
        fitImageBox(img.w, img.h, contentW - 4, 72, drawW, drawH);
        h += drawH + 8;
      }
    } else {
      auto fmt = [](const vnp2::Vm::ChartEntry& x) {
        return x.label.empty() ? x.textValue : (x.label + ": " + x.textValue);
      };
      const std::string l = fmt(e);
      if (i + 1 < entries.size() && entries[i + 1].kind == vnp2::Vm::ChartEntry::kText) {
        const std::string r = fmt(entries[i + 1]);
        if (renderer.getTextWidth(statFont, l.c_str()) <= halfW &&
            renderer.getTextWidth(statFont, r.c_str()) <= halfW) {
          h += statLh + 2;
          ++i;
          continue;
        }
      }
      h += int(wrapPlain(l, contentW, statFont).size()) * statLh + 2;
    }
  }
  return h;
}

int VnReader2Activity::pendingImageHeight() const {
  if (!pack_ || !vm_ || !vm_->hasImage()) return 0;
  if (mode_ != UiMode::kStory && mode_ != UiMode::kStats) return 0;
  vnp2::ImageEntry img;
  if (!pack_->imageAt(static_cast<uint32_t>(vm_->pendingImage()), &img)) return 0;
  const bool hasStatsOrChoices = !options_.empty() || !vm_->chart().empty();
  const bool showHeader = !(immersiveMode_ && mode_ == UiMode::kStory && !hasStatsOrChoices);
  const int availH = std::max(60, contentBottomY() - contentTopY(showHeader));
  const int pct = (mode_ == UiMode::kStats || !vm_->chart().empty()) ? 28 : 55;
  const int maxImgH = std::max(40, (availH * pct) / 100);
  const int contentW = renderer.getScreenWidth() - 2 * marginX();
  int drawW = 0, drawH = 0;
  fitImageBox(img.w, img.h, contentW - 4, maxImgH, drawW, drawH);
  return drawH + 12;
}

void VnReader2Activity::layoutText(const std::string& rawText) {
  const int fontId = SETTINGS.getReaderFontId();
  const int lh = lineHeight();
  const int maxWidth = renderer.getScreenWidth() - 2 * marginX();
  const int spaceW = renderer.getSpaceWidth(fontId);

  layoutBuf_.clear();
  runs_.clear();
  layoutLines_.clear();
  pageRanges_.clear();

  struct WordSeg {
    uint32_t off;
    uint16_t len;
    uint8_t style;
  };
  std::vector<WordSeg> wordSegs;
  std::vector<StyledRun> curLineRuns;
  int curLineW = 0;
  uint8_t curGapBefore = 0;

  auto flushLine = [&]() {
    if (curLineRuns.empty()) return;
    LayoutLine ln;
    ln.firstRun = uint16_t(runs_.size());
    ln.runCount = uint16_t(curLineRuns.size());
    ln.gapBefore = curGapBefore;
    curGapBefore = 0;
    for (const auto& r : curLineRuns) runs_.push_back(r);
    layoutLines_.push_back(ln);
    curLineRuns.clear();
    curLineW = 0;
  };

  auto appendRunToLine = [&](uint32_t off, uint16_t len, uint8_t style) {
    if (!len) return;
    if (!curLineRuns.empty()) {
      auto& back = curLineRuns.back();
      if (back.style == style && back.off + back.len == off) {
        back.len = uint16_t(back.len + len);
        return;
      }
    }
    curLineRuns.push_back(StyledRun{off, len, style});
  };

  auto measureSeg = [&](uint32_t off, uint16_t len, uint8_t style) -> int {
    const std::string tmp(layoutBuf_, off, len);
    return renderer.getTextAdvanceX(fontId, tmp.c_str(), styleFromMask(style));
  };

  auto flushWord = [&]() {
    if (wordSegs.empty()) return;
    int wordW = 0;
    for (const auto& ws : wordSegs) wordW += measureSeg(ws.off, ws.len, ws.style);

    if (!curLineRuns.empty() && curLineW + spaceW + wordW > maxWidth) {
      flushLine();
    }
    if (!curLineRuns.empty()) {
      const uint32_t spOff = uint32_t(layoutBuf_.size());
      layoutBuf_.push_back(' ');
      appendRunToLine(spOff, 1, 0);
      curLineW += spaceW;
    }

    if (wordW <= maxWidth) {
      for (const auto& ws : wordSegs) appendRunToLine(ws.off, ws.len, ws.style);
      curLineW += wordW;
      wordSegs.clear();
      return;
    }

    // Hard-wrap oversized tokens at UTF-8 codepoint boundaries.
    for (const auto& ws : wordSegs) {
      uint32_t pos = 0;
      while (pos < ws.len) {
        uint32_t end = pos + 1;
        while (end < ws.len && (uint8_t(layoutBuf_[ws.off + end]) & 0xC0u) == 0x80u) ++end;
        uint32_t fitEnd = end;
        while (end < ws.len) {
          uint32_t nextEnd = end + 1;
          while (nextEnd < ws.len && (uint8_t(layoutBuf_[ws.off + nextEnd]) & 0xC0u) == 0x80u) {
            ++nextEnd;
          }
          const int w = measureSeg(ws.off + pos, uint16_t(nextEnd - pos), ws.style);
          if (curLineW + w > maxWidth && fitEnd > pos) break;
          fitEnd = nextEnd;
          end = nextEnd;
        }
        const int chunkW = measureSeg(ws.off + pos, uint16_t(fitEnd - pos), ws.style);
        if (!curLineRuns.empty() && curLineW + chunkW > maxWidth) flushLine();
        appendRunToLine(ws.off + pos, uint16_t(fitEnd - pos), ws.style);
        curLineW += chunkW;
        pos = fitEnd;
        if (pos < ws.len) flushLine();
      }
    }
    wordSegs.clear();
  };

  uint8_t style = 0;
  bool paraHasText = false;
  bool pendingParaGap = false;
  size_t i = 0;
  while (i < rawText.size()) {
    const char c = rawText[i];
    if (c == '\r') { ++i; continue; }
    if (c == '\n' || rawText.compare(i, 4, "[br]") == 0) {
      i += (c == '\n' ? 1 : 4);
      flushWord();
      if (paraHasText) {
        flushLine();
        paraHasText = false;
      } else {
        pendingParaGap = true;
      }
      style = 0;
      continue;
    }
    if (c == '[') {
      if (rawText.compare(i, 3, "[b]") == 0) { style |= 1u; i += 3; continue; }
      if (rawText.compare(i, 4, "[/b]") == 0) { style &= ~1u; i += 4; continue; }
      if (rawText.compare(i, 3, "[i]") == 0) { style |= 2u; i += 3; continue; }
      if (rawText.compare(i, 4, "[/i]") == 0) { style &= ~2u; i += 4; continue; }
      static const char* kDrop[] = {"[u]", "[/u]", "[center]", "[/center]", "[b1]", "[i1]", "[/i1]"};
      bool dropped = false;
      for (const char* tag : kDrop) {
        const size_t n = std::strlen(tag);
        if (rawText.compare(i, n, tag) == 0) { i += n; dropped = true; break; }
      }
      if (dropped) continue;
    }
    if (c == ' ' || c == '\t') {
      flushWord();
      ++i;
      continue;
    }
    if (!paraHasText && pendingParaGap) {
      curGapBefore = 6;
      pendingParaGap = false;
    }
    paraHasText = true;
    const uint32_t segStart = uint32_t(layoutBuf_.size());
    while (i < rawText.size()) {
      const char ch = rawText[i];
      if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '[') break;
      layoutBuf_.push_back(ch);
      ++i;
    }
    const uint16_t segLen = uint16_t(layoutBuf_.size() - segStart);
    if (segLen > 0) wordSegs.push_back(WordSeg{segStart, segLen, style});
  }
  flushWord();
  flushLine();

  const bool hasStatsOrChoices =
      !options_.empty() || (vm_ && !vm_->chart().empty() && (mode_ == UiMode::kStory || mode_ == UiMode::kStats));
  const bool showHeader = !(immersiveMode_ && mode_ == UiMode::kStory && !hasStatsOrChoices);
  const int usableH = std::max(lh, contentBottomY() - contentTopY(showHeader));
  const int firstImgH = pendingImageHeight();
  const int firstUsableH = std::max(lh, usableH - firstImgH);

  const int extraChartH = chartHeight();
  const int extraOptsH = options_.empty() ? 0 : (optionsHeight() + 10);
  const int tailReserveH = (extraChartH > 0 ? extraChartH + 6 : 0) + extraOptsH;
  const int finalTextH = std::max(0, usableH - tailReserveH);
  const int firstFinalTextH = std::max(0, firstUsableH - tailReserveH);

  const int total = int(layoutLines_.size());
  if (total == 0) {
    pageRanges_.emplace_back(0, 0);
  } else {
    int pos = 0;
    while (pos < total) {
      const bool isFirst = pageRanges_.empty();
      const int curUsableH = isFirst ? firstUsableH : usableH;
      const int curFinalH = isFirst ? firstFinalTextH : finalTextH;
      // Check if everything remaining fits on one final page alongside chart + choices.
      int remH = 0;
      for (int k = pos; k < total; ++k) {
        remH += lh + (k > pos ? int(layoutLines_[size_t(k)].gapBefore) : 0);
      }
      if (remH <= curFinalH) {
        pageRanges_.emplace_back(pos, total - pos);
        pos = total;
        break;
      }
      int pageH = 0;
      int take = 0;
      while (pos + take < total) {
        const int stepH = lh + (take > 0 ? int(layoutLines_[size_t(pos + take)].gapBefore) : 0);
        if (take > 0 && pageH + stepH > curUsableH) break;
        pageH += stepH;
        ++take;
      }
      if (take == 0) take = 1;
      pageRanges_.emplace_back(pos, take);
      pos += take;
    }
    // Verify last page actually fits tailReserveH; if not, append a dedicated tail page.
    const auto& last = pageRanges_.back();
    const int lastFinalH = (pageRanges_.size() == 1) ? firstFinalTextH : finalTextH;
    int lastH = 0;
    for (int k = last.first; k < last.first + last.second; ++k) {
      lastH += lh + (k > last.first ? int(layoutLines_[size_t(k)].gapBefore) : 0);
    }
    if (tailReserveH > 0 && lastH > lastFinalH) {
      pageRanges_.emplace_back(total, 0);
    }
  }
  pageCount_ = std::max(1, int(pageRanges_.size()));
  choiceScroll_ = 0;
}

void VnReader2Activity::paintSlotMenu() {
  const int W = renderer.getScreenWidth();
  const int mx = marginX();
  const int contentW = W - 2 * mx;
  const int perPage = 3;
  const int totalPages = (kSlotCount + perPage - 1) / perPage;
  const int pageIdx = std::max(0, std::min(totalPages - 1, choiceIndex_ / perPage));
  const int startSlot = pageIdx * perPage;

  renderer.clearScreen();
  char tag[32];
  snprintf(tag, sizeof(tag), "%s %d/%d", slotSaveMode_ ? "Save" : "Load", pageIdx + 1, totalPages);
  drawChrome(storyTitle(), tag);

  const int topY = contentTopY(true);
  const int botY = contentBottomY();
  const int gapY = 10;
  const int cardH = std::max(134, (botY - topY - (perPage - 1) * gapY) / perPage);

  for (int i = 0; i < perPage && startSlot + i < kSlotCount; ++i) {
    const int idx = startSlot + i;
    const int cy = topY + i * (cardH + gapY);
    const bool sel = (idx == choiceIndex_);
    const std::string& scene = (size_t(idx) < options_.size()) ? options_[size_t(idx)] : std::string();
    const bool has = !scene.empty();

    renderer.fillRect(mx, cy, contentW, cardH, false);
    if (sel) {
      renderer.drawRect(mx, cy, contentW, cardH, 3, true);
    } else {
      renderer.drawRect(mx, cy, contentW, cardH, 1, true);
    }

    const int hdrH = 32;
    if (sel) {
      renderer.fillRect(mx + 2, cy + 2, contentW - 4, hdrH, true);
    } else {
      renderer.fillRect(mx + 1, cy + hdrH, contentW - 2, 1, true);
    }
    char label[48];
    if (confirmSlot_ == idx + 1) {
      snprintf(label, sizeof(label), "Overwrite Slot %d? Press Save", idx + 1);
    } else {
      snprintf(label, sizeof(label), idx == 0 ? "Slot 1 (Quick)" : "Slot %d", idx + 1);
    }
    renderer.drawText(UI_10_FONT_ID, mx + 10, cy + 6, label, !sel, EpdFontFamily::BOLD);

    const int thumbW = 72;
    const int thumbH = 120;
    const int tx = mx + 12;
    const int ty = cy + hdrH + std::max(6, (cardH - hdrH - thumbH) / 2);
    if (size_t(idx) < slotThumbs_.size() && slotThumbs_[size_t(idx)].w > 0) {
      vnthumb::draw(renderer, tx, ty, slotThumbs_[size_t(idx)], false);
    } else {
      renderer.drawRect(tx, ty, thumbW, thumbH, 1, true);
      const char* emptyLbl = has ? "Saved" : "Empty";
      const int ew = renderer.getTextWidth(UI_10_FONT_ID, emptyLbl);
      renderer.drawText(UI_10_FONT_ID, tx + std::max(2, (thumbW - ew) / 2), ty + thumbH / 2 - 7, emptyLbl, true);
    }

    const int infoX = tx + thumbW + 14;
    const int infoW = std::max(40, mx + contentW - infoX - 10);
    const std::string desc = has ? scene : "(empty slot)";
    int ly = cy + hdrH + 10;
    const int lh = std::max(16, renderer.getLineHeight(UI_10_FONT_ID) + 2);
    for (const auto& line : wrapPlain(desc, infoW, UI_10_FONT_ID)) {
      if (ly + lh > cy + cardH - 8) break;
      renderer.drawText(UI_10_FONT_ID, infoX, ly, line.c_str(), true);
      ly += lh;
    }
  }

  const bool canSave = vm_ && storyStarted_ && !storyFinished_ && !vm_->inStats() && !vm_->hasInput();
  drawButtonBar("Back", slotSaveMode_ ? "Save" : "Load",
                (returnMode_ != UiMode::kStartMenu && canSave) ? (slotSaveMode_ ? "-> Load" : "-> Save") : "Prev",
                "Next");
  renderer.displayBuffer(HalDisplay::HALF_REFRESH);
}

void VnReader2Activity::paint(bool full) {
  if (mode_ == UiMode::kSlotMenu) {
    paintSlotMenu();
    return;
  }
  const int fontId = SETTINGS.getReaderFontId();
  const int lh = lineHeight();
  const int screenW = renderer.getScreenWidth();
  const int mx = marginX();
  const int contentW = screenW - 2 * mx;

  renderer.clearScreen();

  const bool hasChart = vm_ && !vm_->chart().empty() && (mode_ == UiMode::kStory || mode_ == UiMode::kStats);
  const bool showChoices = !options_.empty() && (page_ + 1 == pageCount_);
  const bool showChart = hasChart && (page_ + 1 == pageCount_);
  const bool showHeader = !(immersiveMode_ && mode_ == UiMode::kStory && !showChoices && !showChart);

  std::string title = storyTitle();
  std::string rightTag;
  if (mode_ == UiMode::kStats) {
    rightTag = pageCount_ > 1 ? ("Stats " + std::to_string(page_ + 1) + "/" + std::to_string(pageCount_)) : "Stats";
  } else if (mode_ == UiMode::kInGameMenu) {
    rightTag = "Menu";
  } else if (mode_ == UiMode::kFontMenu) {
    rightTag = "Font & Display";
  } else if (mode_ == UiMode::kSlotMenu) {
    rightTag = "Save / Load";
  } else if (mode_ == UiMode::kBacklog) {
    rightTag = "Backlog " + std::to_string(page_ + 1) + "/" + std::to_string(pageCount_);
  } else if (mode_ == UiMode::kAchievements) {
    rightTag = "Achievements";
  } else if (pageCount_ > 1) {
    rightTag = std::to_string(page_ + 1) + "/" + std::to_string(pageCount_);
  }

  if (showHeader) {
    drawChrome(title, rightTag);
  } else {
    GUI.drawDisplayStatusBar(renderer, UITheme::getHeaderRect(renderer, 0).y);
  }

  int first = 0;
  int count = 0;
  if (!pageRanges_.empty()) {
    const int p = std::max(0, std::min(page_, int(pageRanges_.size()) - 1));
    first = pageRanges_[size_t(p)].first;
    count = pageRanges_[size_t(p)].second;
  }

  int y = contentTopY(showHeader);

  if (page_ == 0 && (mode_ == UiMode::kStory || mode_ == UiMode::kStats) && vm_ && vm_->hasImage()) {
    vnp2::ImageEntry img;
    if (pack_ && pack_->imageAt(static_cast<uint32_t>(vm_->pendingImage()), &img)) {
      const int availH = std::max(60, contentBottomY() - y);
      const int pct = (mode_ == UiMode::kStats || hasChart) ? 28 : 55;
      const int maxImgH = std::max(40, (availH * pct) / 100);
      int drawW = 0, drawH = 0;
      fitImageBox(img.w, img.h, contentW - 4, maxImgH, drawW, drawH);
      const uint8_t al = vm_->pendingImageAlign();
      int imgX = mx + (contentW - drawW) / 2;
      if (al == 1) imgX = mx + 2;
      else if (al == 2) imgX = mx + contentW - drawW - 2;
      const int imgY = y + 2;
      drawScaledMonoImage(renderer, *pack_, static_cast<uint32_t>(vm_->pendingImage()),
                          img, imgX, imgY, drawW, drawH);
      renderer.drawRect(imgX - 1, imgY - 1, drawW + 2, drawH + 2, true);
      y += drawH + 12;
    }
  }

  for (int i = first; i < int(layoutLines_.size()) && i < first + count; ++i) {
    const auto& ln = layoutLines_[size_t(i)];
    if (i > first) y += ln.gapBefore;
    int x = mx;
    for (uint16_t r = 0; r < ln.runCount; ++r) {
      const auto& run = runs_[size_t(ln.firstRun) + r];
      const auto st = styleFromMask(run.style);
      if (run.len == 1 && layoutBuf_[run.off] == ' ') {
        x += renderer.getSpaceWidth(fontId, st);
        continue;
      }
      const std::string piece(layoutBuf_, run.off, run.len);
      renderer.drawText(fontId, x, y, piece.c_str(), true, st);
      x += renderer.getTextAdvanceX(fontId, piece.c_str(), st);
    }
    y += lh;
  }

  const int maxY = contentBottomY();

  // ---- Inline *stat_chart block -------------------------------------------
  if (showChart) {
    if (count > 0) y += 6;
    const int chartTop = y;
    const int choiceReserve =
        showChoices ? std::min(optionsHeight() + 14, std::max(72, ((maxY - chartTop) * 2) / 5)) : 0;
    const int chartMaxY = showChoices ? std::max(chartTop + 36, maxY - choiceReserve) : maxY;
    const int halfW = (contentW - kColGap) / 2;
    const int statFont = optionFontId();
    const int statLh = renderer.getLineHeight(statFont) + 3;
    const auto& entries = vm_->chart();
    chartHasMore_ = false;
    size_t renderedEntries = 0;

    auto fmtText = [](const vnp2::Vm::ChartEntry& e) {
      return e.label.empty() ? e.textValue : (e.label + ": " + e.textValue);
    };

    for (size_t i = chartScroll_; i < entries.size(); ++i) {
      const auto& e = entries[i];
      if (e.kind == vnp2::Vm::ChartEntry::kBanner) {
        vnp2::ImageEntry img;
        if (pack_ && e.imageIdx >= 0 && pack_->imageAt(static_cast<uint32_t>(e.imageIdx), &img)) {
          int drawW = 0, drawH = 0;
          fitImageBox(img.w, img.h, contentW - 4, 72, drawW, drawH);
          const int needed = drawH + 8;
          if (i > chartScroll_ && y + needed > chartMaxY) { chartHasMore_ = true; break; }
          int imgX = mx + (contentW - drawW) / 2;
          if (e.align == 1) imgX = mx + 2;
          else if (e.align == 2) imgX = mx + contentW - drawW - 2;
          const int imgY = y;
          drawScaledMonoImage(renderer, *pack_, static_cast<uint32_t>(e.imageIdx),
                              img, imgX, imgY, drawW, drawH);
          y += drawH + 8;
          ++renderedEntries;
        }
        continue;
      }
      if (e.kind == vnp2::Vm::ChartEntry::kPercent) {
        const int needed = statLh + 2 + kBarHeight + 10;
        if (i > chartScroll_ && y + needed > chartMaxY) { chartHasMore_ = true; break; }
        char pct[16] = {0};
        snprintf(pct, sizeof(pct), "%d%%", int(e.value + 0.5));
        const int pctW = renderer.getTextWidth(statFont, pct);
        const std::string lbl = renderer.truncatedText(
            statFont, e.label.c_str(), std::max(40, contentW - pctW - 8), EpdFontFamily::BOLD);
        renderer.drawText(statFont, mx, y, lbl.c_str(), true, EpdFontFamily::BOLD);
        renderer.drawText(statFont, screenW - mx - pctW, y, pct, true, EpdFontFamily::REGULAR);
        y += statLh + 2;
        renderer.drawRect(mx, y, contentW, kBarHeight, 1, true);
        const int fill = int((contentW - 4) * (e.value / 100.0));
        if (fill > 0) renderer.fillRect(mx + 2, y + 2, fill, kBarHeight - 4, true);
        y += kBarHeight + 10;
        ++renderedEntries;
      } else if (e.kind == vnp2::Vm::ChartEntry::kOpposed) {
        const int needed = statLh + 2 + kBarHeight + 10;
        if (i > chartScroll_ && y + needed > chartMaxY) { chartHasMore_ = true; break; }
        const int rightW = renderer.getTextWidth(statFont, e.right.c_str(), EpdFontFamily::BOLD);
        const std::string leftLbl = renderer.truncatedText(
            statFont, e.left.c_str(), std::max(40, contentW - rightW - 12), EpdFontFamily::BOLD);
        renderer.drawText(statFont, mx, y, leftLbl.c_str(), true, EpdFontFamily::BOLD);
        renderer.drawText(statFont, screenW - mx - rightW, y, e.right.c_str(), true, EpdFontFamily::BOLD);
        y += statLh + 2;
        renderer.drawRect(mx, y, contentW, kBarHeight, 1, true);
        const int fill = int((contentW - 4) * (e.value / 100.0));
        if (fill > 0) renderer.fillRect(mx + 2, y + 2, fill, kBarHeight - 4, true);
        renderer.drawLine(mx + contentW / 2, y - 2, mx + contentW / 2, y + kBarHeight + 1, 1, true);
        y += kBarHeight + 10;
        ++renderedEntries;
      } else {
        const std::string leftTxt = fmtText(e);
        if (i + 1 < entries.size() && entries[i + 1].kind == vnp2::Vm::ChartEntry::kText) {
          const std::string rightTxt = fmtText(entries[i + 1]);
          const int lw = renderer.getTextWidth(statFont, leftTxt.c_str());
          const int rw = renderer.getTextWidth(statFont, rightTxt.c_str());
          if (lw <= halfW && rw <= halfW) {
            if (i > chartScroll_ && y + statLh > chartMaxY) { chartHasMore_ = true; break; }
            renderer.drawText(statFont, mx, y, leftTxt.c_str());
            renderer.drawText(statFont, screenW - mx - rw, y, rightTxt.c_str());
            y += statLh + 2;
            renderedEntries += 2;
            ++i;
            continue;
          }
        }
        const auto rows = wrapPlain(leftTxt, contentW, statFont);
        const int blockH = int(rows.size()) * statLh + 2;
        if (i > chartScroll_ && y + blockH > chartMaxY) { chartHasMore_ = true; break; }
        for (const auto& r : rows) {
          renderer.drawText(statFont, mx, y, r.c_str());
          y += statLh;
        }
        y += 2;
        ++renderedEntries;
      }
    }
    if (!showChoices && (chartScroll_ > 0 || chartHasMore_)) {
      drawScrollBar(chartTop, chartMaxY, chartScroll_, renderedEntries, entries.size());
    }
  }

  // ---- Choice Boxes (2-col grid for short options, 1-col cards otherwise) -
  if (showChoices) {
    const int optFont = optionFontId();
    const int optLh = renderer.getLineHeight(optFont) + 2;

    if (useTwoColChoices()) {
      const int colW = (contentW - kColGap) / 2;
      const int rowH = optLh + 2 * kBoxPadY;
      const int totalRows = int((options_.size() + 1) / 2);
      const int totalGridH = totalRows * rowH + std::max(0, totalRows - 1) * kBoxGap;
      const int gridMinTop = std::min(y + (count > 0 || showChart ? 10 : 0), std::max(y, maxY - rowH));
      const int gridTop = std::max(gridMinTop, maxY - totalGridH);
      const int maxVisRows = std::max(1, (maxY - gridTop + kBoxGap) / (rowH + kBoxGap));

      size_t startRow = choiceScroll_ / 2;
      const size_t selRow = size_t(choiceIndex_) / 2;
      if (selRow < startRow) startRow = selRow;
      if (selRow >= startRow + size_t(maxVisRows)) startRow = selRow - size_t(maxVisRows) + 1;
      choiceScroll_ = startRow * 2;

      for (size_t i = choiceScroll_; i < options_.size(); ++i) {
        const size_t row = i / 2 - startRow;
        if (int(row) >= maxVisRows) break;
        const int col = int(i % 2);
        const int bx = mx + col * (colW + kColGap);
        const int by = gridTop + int(row) * (rowH + kBoxGap);
        if (row > 0 && by + rowH > maxY) break;
        const bool sel = int(i) == choiceIndex_;
        if (sel) renderer.fillRect(bx, by, colW, rowH, true);
        else renderer.drawRect(bx, by, colW, rowH, 1, true);
        const std::string txt = optionDisplayText(i);
        renderer.drawText(optFont, bx + kBoxPadX, by + kBoxPadY, txt.c_str(), !sel,
                          sel ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
      }
      drawScrollBar(gridTop, maxY, startRow, size_t(maxVisRows), size_t(totalRows));
    } else {
      y += (count > 0 || showChart ? 10 : 0);
      const int optWidth = contentW - 2 * kBoxPadX;
      if (choiceIndex_ < int(choiceScroll_)) choiceScroll_ = size_t(choiceIndex_);
      auto optBoxH = [&](size_t idx) {
        const int rows = int(wrapPlain(optionDisplayText(idx), optWidth, optFont, EpdFontFamily::BOLD).size());
        return rows * optLh + 2 * kBoxPadY;
      };
      if (!options_.empty()) {
        const int selH = optBoxH(size_t(choiceIndex_));
        if (y + selH > maxY) y = std::max(contentTopY(showHeader), maxY - selH);
      }
      const int listTop = y;
      while (int(choiceScroll_) < choiceIndex_) {
        int needed = y;
        for (size_t i = choiceScroll_; i <= size_t(choiceIndex_); ++i) {
          needed += optBoxH(i) + kBoxGap;
        }
        if (needed - kBoxGap <= maxY) break;
        ++choiceScroll_;
      }
      size_t visCount = 0;
      for (size_t i = choiceScroll_; i < options_.size(); ++i) {
        const bool sel = int(i) == choiceIndex_;
        const auto style = sel ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
        const auto rows = wrapPlain(optionDisplayText(i), optWidth, optFont, style);
        const int boxH = int(rows.size()) * optLh + 2 * kBoxPadY;
        if (visCount > 0 && y + boxH > maxY) break;
        if (sel) renderer.fillRect(mx, y, contentW, boxH, true);
        else renderer.drawRect(mx, y, contentW, boxH, 1, true);
        for (size_t r = 0; r < rows.size(); ++r) {
          renderer.drawText(optFont, mx + kBoxPadX, y + kBoxPadY + int(r) * optLh,
                            rows[r].c_str(), !sel, style);
        }
        y += boxH + kBoxGap;
        ++visCount;
      }
      drawScrollBar(listTop, maxY, choiceScroll_, visCount, options_.size());
    }
  }

  if (!toast_.empty()) {
    const int th = renderer.getLineHeight(UI_10_FONT_ID) + 8;
    const int ty = maxY - th;
    renderer.fillRect(mx, ty, contentW, th, true);
    const int tw = renderer.getTextWidth(UI_10_FONT_ID, toast_.c_str(), EpdFontFamily::BOLD);
    renderer.drawText(UI_10_FONT_ID, (screenW - tw) / 2, ty + 4, toast_.c_str(), false,
                      EpdFontFamily::BOLD);
    toast_.clear();
  }

  // ---- Bottom 4-Tab Bar ---------------------------------------------------
  if (mode_ == UiMode::kStory) {
    const char* leftLabel = (vm_ && vm_->hasStatsScene()) ? "Stats" : "Log";
    const char* midLabel = showChoices ? "Select" : (storyFinished_ ? "Exit" : "Next");
    drawButtonBar("Menu", midLabel, leftLabel, "Font");
  } else if (mode_ == UiMode::kStats) {
    const char* midLabel = showChoices ? "Select" : "Continue";
    drawButtonBar("Story", midLabel, "Up", "Down");
  } else if (mode_ == UiMode::kBacklog || mode_ == UiMode::kAchievements) {
    drawButtonBar("Back", "Close", page_ > 0 ? "Prev" : "", page_ + 1 < pageCount_ ? "Next" : "");
  } else if (mode_ == UiMode::kFontMenu) {
    drawButtonBar("Back", "Toggle", "Up", "Down");
  } else {
    drawButtonBar("Back", "Select", "Up", "Down");
  }

  const bool doFull = full || textRefreshes_ >= kMaxTextRefreshes;
  renderer.displayBuffer(doFull ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  textRefreshes_ = doFull ? 0 : textRefreshes_ + 1;
}

void VnReader2Activity::paintMessage(const std::string& title, const std::string& body) {
  const int fontId = SETTINGS.getReaderFontId();
  renderer.clearScreen();
  drawChrome(storyTitle());
  const int w = renderer.getScreenWidth();
  const int midY = (contentTopY() + contentBottomY()) / 2;
  renderer.drawCenteredText(UI_12_FONT_ID, midY - 36, title.c_str(), true, EpdFontFamily::BOLD);
  int y = midY;
  for (auto& l : wrapPlain(body, w - 2 * marginX())) {
    renderer.drawCenteredText(fontId, y, l.c_str());
    y += lineHeight();
  }
  drawButtonBar("Back", "", "", "");
  renderer.displayBuffer(HalDisplay::HALF_REFRESH);
  if (!title.empty() && title != "The End" && title != "Stopped") logLine(title + ": " + body);
}

void VnReader2Activity::logLine(const std::string& s) {
  LOG_DBG("VN", "%s", s.c_str());
  static bool rotated = false;
  if (!rotated) {
    rotated = true;
    const std::string prev = std::string(kLogPath) + ".1";
    if (Storage.exists(prev.c_str())) Storage.remove(prev.c_str());
    if (Storage.exists(kLogPath)) Storage.rename(kLogPath, prev.c_str());
  }
  HalFile f = Storage.open(kLogPath, O_WRONLY | O_CREAT | O_APPEND);
  if (!f) return;
  f.print(s.c_str());
  f.print("\n");
  f.close();
}
