#include "VnReaderActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "RecentBooksStore.h"
#include "activities/plugins/FishPetReward.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
constexpr const char* kLogPath = "/vn_v1_debug.txt";
constexpr char kSaveMagic[4] = {'V', 'N', 's', 'v'};
constexpr uint32_t kSaveVersionV1 = 1;
constexpr uint32_t kSaveVersionV2 = 2;
constexpr size_t kSnippetBytes = 48;
constexpr size_t kV2HeaderBytes = 20 + kSnippetBytes;  // magic(4)+ver(4)+pc(4)+frame(4)+page(4)+snippet(48)
constexpr size_t kMaxHistoryBytes = 4096;
constexpr int kSlotCount = vnthumb::kSlotCount;
constexpr int kHintBarH = 34;

void writeU32(uint8_t* dst, uint32_t v) {
  dst[0] = static_cast<uint8_t>(v & 0xFF);
  dst[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
  dst[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
  dst[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

uint32_t readU32(const uint8_t* src) {
  return static_cast<uint32_t>(src[0]) | (static_cast<uint32_t>(src[1]) << 8) |
         (static_cast<uint32_t>(src[2]) << 16) | (static_cast<uint32_t>(src[3]) << 24);
}

std::string utf8Truncate(const std::string& s, size_t maxBytes) {
  if (s.size() <= maxBytes) return s;
  size_t cut = maxBytes;
  while (cut > 0 && (static_cast<uint8_t>(s[cut]) & 0xC0u) == 0x80u) --cut;
  return s.substr(0, cut);
}

std::string flattenSnippet(const std::string& who, const std::string& body, size_t maxBytes) {
  std::string raw;
  if (!who.empty()) raw = who + ": ";
  raw += body;
  for (char& c : raw) {
    if (c == '\n' || c == '\r' || c == '\t') c = ' ';
  }
  return utf8Truncate(raw, maxBytes);
}
}  // namespace

VnReaderActivity::VnReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string packPath)
    : Activity("VnReader", renderer, mappedInput), packPath_(std::move(packPath)) {}

void VnReaderActivity::logf(const char* fmt, ...) {
  char buf[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  LOG_INF("VN1", "%s", buf);
  if (logBuf_.size() < 4096) {
    logBuf_ += buf;
    logBuf_ += '\n';
  }
}

void VnReaderActivity::flushLog() {
  if (logBuf_.empty()) return;
  auto f = Storage.open(kLogPath, O_WRONLY | O_CREAT | O_APPEND);
  if (f) {
    f.write(reinterpret_cast<const uint8_t*>(logBuf_.data()), logBuf_.size());
    f.close();
  }
  logBuf_.clear();
}

std::string VnReaderActivity::baseStem() const {
  std::string out = packPath_;
  auto dot = out.rfind('.');
  if (dot != std::string::npos) out.resize(dot);
  return out;
}

std::string VnReaderActivity::savePath() const { return baseStem() + ".sav"; }

std::string VnReaderActivity::slotPath(int slot) const {
  return baseStem() + ".s" + std::to_string(slot) + ".sav";
}

bool VnReaderActivity::hasAutoSave() const {
  HalFile f;
  if (!Storage.openFileForRead("VN1", savePath(), f)) return false;
  uint8_t hdr[16];
  const size_t n = f.read(hdr, sizeof(hdr));
  f.close();
  if (n < 16 || std::memcmp(hdr, kSaveMagic, 4) != 0) return false;
  const uint32_t ver = readU32(hdr + 4);
  return ver == kSaveVersionV1 || ver == kSaveVersionV2;
}

bool VnReaderActivity::readSlotSnippet(int slot, std::string* snippetOut) const {
  HalFile f;
  if (!Storage.openFileForRead("VN1", slotPath(slot), f)) return false;
  uint8_t hdr[kV2HeaderBytes];
  const size_t n = f.read(hdr, sizeof(hdr));
  f.close();
  if (n < 16 || std::memcmp(hdr, kSaveMagic, 4) != 0) return false;
  const uint32_t ver = readU32(hdr + 4);
  if (ver == kSaveVersionV1) {
    if (snippetOut) *snippetOut = "Saved game";
    return true;
  }
  if (ver != kSaveVersionV2 || n < kV2HeaderBytes) return false;
  if (snippetOut) {
    size_t len = 0;
    while (len < kSnippetBytes && hdr[20 + len] != '\0') ++len;
    snippetOut->assign(reinterpret_cast<const char*>(hdr + 20), len);
  }
  return true;
}

bool VnReaderActivity::saveToFile(const std::string& path) {
  if (!vm_ || finished_) return false;
  HalFile f;
  if (!Storage.openFileForWrite("VN1", path, f)) return false;

  uint8_t hdr[kV2HeaderBytes];
  std::memset(hdr, 0, sizeof(hdr));
  std::memcpy(hdr, kSaveMagic, 4);
  writeU32(hdr + 4, kSaveVersionV2);
  writeU32(hdr + 8, ev_.pc);
  writeU32(hdr + 12, static_cast<uint32_t>(vm_->frame()));
  writeU32(hdr + 16, static_cast<uint32_t>(page_));
  const std::string snip = flattenSnippet(speaker_, text_, kSnippetBytes - 1);
  if (!snip.empty()) std::memcpy(hdr + 20, snip.data(), snip.size());
  f.write(hdr, sizeof(hdr));

  const auto& vars = vm_->vars();
  uint8_t cnt[4];
  writeU32(cnt, static_cast<uint32_t>(vars.size()));
  f.write(cnt, 4);
  for (int32_t v : vars) {
    writeU32(cnt, static_cast<uint32_t>(v));
    f.write(cnt, 4);
  }

  const auto& stk = vm_->callStack();
  writeU32(cnt, static_cast<uint32_t>(stk.size()));
  f.write(cnt, 4);
  for (uint32_t s : stk) {
    writeU32(cnt, s);
    f.write(cnt, 4);
  }
  f.close();
  return true;
}

bool VnReaderActivity::loadFromFile(const std::string& path, bool preservePage) {
  if (!vm_) return false;
  HalFile f;
  if (!Storage.openFileForRead("VN1", path, f)) return false;

  uint8_t baseHdr[20];
  if (f.read(baseHdr, 16) != 16 || std::memcmp(baseHdr, kSaveMagic, 4) != 0) {
    f.close();
    return false;
  }
  const uint32_t ver = readU32(baseHdr + 4);
  if (ver != kSaveVersionV1 && ver != kSaveVersionV2) {
    f.close();
    return false;
  }
  uint32_t savedPage = 0;
  if (ver == kSaveVersionV2) {
    uint8_t rest[4 + kSnippetBytes];
    if (f.read(rest, sizeof(rest)) != sizeof(rest)) {
      f.close();
      return false;
    }
    savedPage = readU32(rest);
  }

  const uint32_t pc = readU32(baseHdr + 8);
  const int32_t frame = static_cast<int32_t>(readU32(baseHdr + 12));

  uint8_t cnt[4];
  if (f.read(cnt, 4) != 4) {
    f.close();
    return false;
  }
  const uint32_t varCount = readU32(cnt);
  if (varCount > 4096) {
    f.close();
    return false;
  }
  std::vector<int32_t> vars(varCount, 0);
  for (uint32_t i = 0; i < varCount; ++i) {
    if (f.read(cnt, 4) != 4) {
      f.close();
      return false;
    }
    vars[i] = static_cast<int32_t>(readU32(cnt));
  }

  if (f.read(cnt, 4) != 4) {
    f.close();
    return false;
  }
  const uint32_t stkCount = readU32(cnt);
  if (stkCount > 256) {
    f.close();
    return false;
  }
  std::vector<uint32_t> stk(stkCount, 0);
  for (uint32_t i = 0; i < stkCount; ++i) {
    if (f.read(cnt, 4) != 4) {
      f.close();
      return false;
    }
    stk[i] = readU32(cnt);
  }
  f.close();

  vm_->setVars(vars);
  vm_->setCallStack(stk);
  vm_->setFrame(frame);
  vm_->setPc(pc);
  storyStarted_ = true;
  finished_ = false;
  lastHistoryPc_ = 0xFFFFFFFFu;
  advanceVm(!preservePage);
  if (preservePage && !lines_.empty()) {
    const size_t totalPages = (lines_.size() + linesPerPage_ - 1) / linesPerPage_;
    page_ = std::min<size_t>(savedPage, totalPages ? totalPages - 1 : 0);
  }
  return true;
}

void VnReaderActivity::resetStory() {
  if (!pack_ || !vm_) return;
  Storage.remove(savePath().c_str());
  vm_->setPc(0);
  vm_->setFrame(-1);
  vm_->setCallStack({});
  vm_->setVars(std::vector<int32_t>(vm_->vars().size(), 0));
  loadedAsset_ = -1;
  paintedAsset_ = -2;
  storyStarted_ = true;
  finished_ = false;
  hideUi_ = false;
  mode_ = UiMode::kStory;
  history_.clear();
  lastHistoryPc_ = 0xFFFFFFFFu;
  toast_.clear();
  errMsg_.clear();
  advanceVm(true);
  requestUpdate(true);
}

void VnReaderActivity::jumpToChapter(uint32_t pc) {
  if (!pack_ || !vm_) return;
  vm_->setPc(pc);
  vm_->setFrame(-1);
  vm_->setCallStack({});
  vm_->setVars(std::vector<int32_t>(vm_->vars().size(), 0));
  loadedAsset_ = -1;
  paintedAsset_ = -2;
  storyStarted_ = true;
  finished_ = false;
  hideUi_ = false;
  mode_ = UiMode::kStory;
  history_.clear();
  lastHistoryPc_ = 0xFFFFFFFFu;
  toast_.clear();
  errMsg_.clear();
  advanceVm(true);
  requestUpdate(true);
}

void VnReaderActivity::onEnter() {
  Activity::onEnter();
  prevOrientation_ = renderer.getOrientation();
  inputReadyAt_ = millis() + 250;

  src_ = std::make_unique<vnp::HalSource>();
  pack_ = std::make_unique<vnp::Pack>();

  std::string err;
  const unsigned long openT0 = millis();
  if (!src_->open(packPath_, "VN1") || !pack_->open(*src_, &err)) {
    errMsg_ = err.empty() ? "Failed to open .vnpack v1" : err;
    logf("open error: %s", errMsg_.c_str());
    flushLog();
    requestUpdate(true);
    return;
  }
  logf("opened %s in %lu ms (assets=%u title=%d)", packPath_.c_str(), millis() - openT0,
       static_cast<unsigned>(pack_->assetCount()), static_cast<int>(pack_->titleAsset()));

  if (pack_->screenW() > pack_->screenH()) {
    renderer.setOrientation(GfxRenderer::LandscapeCounterClockwise);
  } else {
    renderer.setOrientation(GfxRenderer::Portrait);
  }

  APP_STATE.openEpubPath = packPath_;
  APP_STATE.saveToFile();
  {
    const std::string title = (pack_ && !pack_->title().empty()) ? pack_->title() : packPath_;
    RECENT_BOOKS.addOrUpdateBook(packPath_, title, "Visual Novel", "");
    RECENT_BOOKS.saveToFile();
  }

  {
    HalFile cfg;
    if (Storage.openFileForRead("VN1", "/.crosspoint/vn1.cfg", cfg)) {
      uint8_t buf[6];
      if (cfg.read(buf, sizeof(buf)) == sizeof(buf) && std::memcmp(buf, "V1C\x01", 4) == 0) {
        grayEnabled_ = buf[4] != 0;
        statusBar_ = buf[5] != 0;
      }
      cfg.close();
    }
  }

  vm_ = std::make_unique<vnp::VM>(*pack_);
  vm_->setVarCount(pack_->maxVarCount());

  openStartMenu();
  requestUpdate(true);
}

void VnReaderActivity::onExit() {
  if (storyStarted_) {
    saveToFile(savePath());
    fishpet::awardCare(2);
  }
  flushLog();
  vm_.reset();
  pack_.reset();
  src_.reset();
  renderer.setOrientation(prevOrientation_);
  Activity::onExit();
}

void VnReaderActivity::advanceVm(bool resetPage) {
  if (!vm_) return;
  std::string err;
  ev_ = vm_->step(&err);
  if (!err.empty()) {
    errMsg_ = err;
    logf("vm error: %s", err.c_str());
    flushLog();
    return;
  }

  if (ev_.frame >= 0) {
    loadedAsset_ = ev_.frame;
  }
  if (ev_.kind == vnp::Event::kEnd) {
    finished_ = true;
    speaker_.clear();
    text_ = "Story complete.";
    lines_.clear();
    page_ = 0;
    layoutPages();
    return;
  }

  if (ev_.kind == vnp::Event::kMenu) {
    speaker_.clear();
    text_ = pack_->readString(ev_.prompt);
  } else {
    speaker_ = pack_->readString(ev_.who);
    text_ = pack_->readString(ev_.text);
  }

  if (ev_.pc != lastHistoryPc_ && !text_.empty()) {
    lastHistoryPc_ = ev_.pc;
    std::string entry = speaker_.empty() ? text_ : (speaker_ + ": " + text_);
    for (char& c : entry) {
      if (c == '\r') c = ' ';
    }
    if (!history_.empty()) history_ += "\n\n";
    history_ += entry;
    if (history_.size() > kMaxHistoryBytes) {
      size_t cut = history_.size() - 3500;
      const size_t nl = history_.find('\n', cut);
      history_.erase(0, nl != std::string::npos ? nl + 1 : cut);
    }
  }

  menuIndex_ = 0;
  if (resetPage) page_ = 0;
  layoutPages();
  saveToFile(savePath());
}

static std::string stripVnMarkup(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    if (s.compare(i, 3, "[b]") == 0 || s.compare(i, 3, "[i]") == 0) {
      i += 3;
    } else if (s.compare(i, 4, "[/b]") == 0 || s.compare(i, 4, "[/i]") == 0) {
      i += 4;
    } else {
      out.push_back(s[i++]);
    }
  }
  return out;
}

static void updateStyleFlags(const std::string& s, bool& bold, bool& italic) {
  for (size_t i = 0; i < s.size();) {
    if (s.compare(i, 3, "[b]") == 0) {
      bold = true;
      i += 3;
    } else if (s.compare(i, 4, "[/b]") == 0) {
      bold = false;
      i += 4;
    } else if (s.compare(i, 3, "[i]") == 0) {
      italic = true;
      i += 3;
    } else if (s.compare(i, 4, "[/i]") == 0) {
      italic = false;
      i += 4;
    } else {
      ++i;
    }
  }
}

static void drawStyledLine(GfxRenderer& renderer, int fontId, int x, int y, const std::string& line, bool fg) {
  bool bold = false;
  bool italic = false;
  int cx = x;
  size_t i = 0;
  while (i < line.size()) {
    size_t tagPos = line.find('[', i);
    size_t segEnd = (tagPos == std::string::npos) ? line.size() : tagPos;
    if (segEnd > i) {
      const std::string seg = line.substr(i, segEnd - i);
      EpdFontFamily::Style style = EpdFontFamily::REGULAR;
      if (bold && italic) style = EpdFontFamily::BOLD_ITALIC;
      else if (bold) style = EpdFontFamily::BOLD;
      else if (italic) style = EpdFontFamily::ITALIC;
      renderer.ensureSdCardFontReady(fontId, seg.c_str(), style == EpdFontFamily::REGULAR ? 0x01 : 0x0F);
      renderer.drawText(fontId, cx, y, seg.c_str(), fg, style);
      cx += renderer.getTextWidth(fontId, seg.c_str(), style);
      i = segEnd;
    }
    if (i < line.size()) {
      if (line.compare(i, 3, "[b]") == 0) {
        bold = true;
        i += 3;
      } else if (line.compare(i, 4, "[/b]") == 0) {
        bold = false;
        i += 4;
      } else if (line.compare(i, 3, "[i]") == 0) {
        italic = true;
        i += 3;
      } else if (line.compare(i, 4, "[/i]") == 0) {
        italic = false;
        i += 4;
      } else {
        const std::string ch(1, line[i++]);
        EpdFontFamily::Style style = (bold && italic) ? EpdFontFamily::BOLD_ITALIC
                                   : bold             ? EpdFontFamily::BOLD
                                   : italic           ? EpdFontFamily::ITALIC
                                                      : EpdFontFamily::REGULAR;
        renderer.drawText(fontId, cx, y, ch.c_str(), fg, style);
        cx += renderer.getTextWidth(fontId, ch.c_str(), style);
      }
    }
  }
}

void VnReaderActivity::wrapTextLines(const std::string& srcText, int fontId, int maxW,
                                     std::vector<std::string>& outLines) const {
  outLines.clear();
  if (srcText.empty()) return;
  const std::string plain = stripVnMarkup(srcText);
  renderer.ensureSdCardFontReady(fontId, plain.c_str());

  bool lineBold = false;
  bool lineItalic = false;
  size_t pos = 0;
  const size_t n = srcText.size();
  while (pos < n) {
    size_t nl = srcText.find('\n', pos);
    size_t paraEnd = (nl == std::string::npos) ? n : nl;
    if (paraEnd == pos) {
      outLines.push_back("");
      pos = paraEnd + 1;
      continue;
    }

    std::string cur;
    auto prefixForState = [&]() -> std::string {
      std::string p;
      if (lineBold) p += "[b]";
      if (lineItalic) p += "[i]";
      return p;
    };
    size_t i = pos;
    while (i < paraEnd) {
      while (i < paraEnd && srcText[i] == ' ') ++i;
      if (i >= paraEnd) break;
      size_t wEnd = srcText.find(' ', i);
      if (wEnd == std::string::npos || wEnd > paraEnd) wEnd = paraEnd;
      std::string word = srcText.substr(i, wEnd - i);
      std::string cand = cur.empty() ? (prefixForState() + word) : (cur + " " + word);

      if (renderer.getTextWidth(fontId, stripVnMarkup(cand).c_str()) <= maxW) {
        cur = std::move(cand);
        updateStyleFlags(word, lineBold, lineItalic);
        i = wEnd;
      } else if (!cur.empty()) {
        outLines.push_back(std::move(cur));
        cur.clear();
      } else {
        std::string plainWord = stripVnMarkup(word);
        size_t cut = 1;
        while (cut < plainWord.size()) {
          size_t next = cut + 1;
          while (next < plainWord.size() && (static_cast<uint8_t>(plainWord[next]) & 0xC0u) == 0x80u) ++next;
          std::string slice = plainWord.substr(0, next);
          if (renderer.getTextWidth(fontId, slice.c_str()) > maxW) break;
          cut = next;
        }
        outLines.push_back(prefixForState() + plainWord.substr(0, cut));
        if (cut >= plainWord.size()) {
          updateStyleFlags(word, lineBold, lineItalic);
          i = wEnd;
        } else {
          // Fallback: advance past the word if single unbreakable token overflowed
          updateStyleFlags(word, lineBold, lineItalic);
          i = wEnd;
        }
      }
    }
    if (!cur.empty()) outLines.push_back(std::move(cur));
    pos = (nl == std::string::npos) ? n : (nl + 1);
  }
}

void VnReaderActivity::layoutPages() {
  lines_.clear();
  if (!pack_ || text_.empty()) return;

  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const bool isLandscape = (renderer.getOrientation() == GfxRenderer::LandscapeCounterClockwise);
  const int rightMargin = isLandscape ? 58 : 24;
  const int bottomReserve = isLandscape ? 6 : kHintBarH;
  const int bandH = pack_->bandH() ? pack_->bandH() : 156;
  const int bandY = pack_->bandH() ? pack_->bandY() : (H - bandH);
  const int fontId = SETTINGS.getReaderFontId();
  const int lineH = std::max(14, renderer.getLineHeight(fontId) + 2);
  const int marginX = 24;
  const int maxW = std::max(80, W - marginX - rightMargin);

  const int textTop = bandY + 8;
  const int contentBottom = std::min(bandY + bandH, H - bottomReserve) - 4;
  linesPerPage_ = static_cast<size_t>(std::max(1, (contentBottom - textTop) / lineH));

  wrapTextLines(text_, fontId, maxW, lines_);
}

void VnReaderActivity::chooseItem(int visibleIdx) {
  if (!vm_ || ev_.kind != vnp::Event::kMenu) return;
  vm_->choose(visibleIdx, ev_);
  advanceVm(true);
  requestUpdate(true);
}

void VnReaderActivity::openStartMenu() {
  mode_ = UiMode::kStartMenu;
  returnMode_ = UiMode::kStartMenu;
  paintedStartArt_ = false;
  overlayCursor_ = 0;
  overlayItems_.clear();
  overlaySelectable_.clear();
  overlayActions_.clear();

  if (hasAutoSave()) {
    overlayItems_.push_back("Continue");
    overlaySelectable_.push_back(true);
    overlayActions_.push_back(kActContinue);
  }
  overlayItems_.push_back("New Game");
  overlaySelectable_.push_back(true);
  overlayActions_.push_back(kActNewGame);

  overlayItems_.push_back("Load Slot");
  overlaySelectable_.push_back(true);
  overlayActions_.push_back(kActSlots);

  if (pack_ && !pack_->chapters().empty()) {
    overlayItems_.push_back("Chapters / Acts");
    overlaySelectable_.push_back(true);
    overlayActions_.push_back(kActChapters);
  }
  if (pack_ && pack_->assetCount() > 0) {
    overlayItems_.push_back("CG Gallery");
    overlaySelectable_.push_back(true);
    overlayActions_.push_back(kActGallery);
  }
  overlayItems_.push_back("Font & Display");
  overlaySelectable_.push_back(true);
  overlayActions_.push_back(kActFont);

  overlayItems_.push_back("Exit");
  overlaySelectable_.push_back(true);
  overlayActions_.push_back(kActExit);
}

void VnReaderActivity::openMainMenu() {
  vnthumb::capture(renderer, pendingThumb_);
  mode_ = UiMode::kMenu;
  returnMode_ = UiMode::kStory;
  overlayCursor_ = 0;
  overlayItems_.clear();
  overlaySelectable_.clear();
  overlayActions_.clear();

  auto push = [&](const char* label, OverlayAction act) {
    overlayItems_.push_back(label);
    overlaySelectable_.push_back(true);
    overlayActions_.push_back(act);
  };
  push("Resume Story", kActResume);
  push("Quick Save (Slot 1)", kActQuickSave);
  push(autoSkip_ ? "Auto-Skip: On" : "Auto-Skip: Off", kActAutoSkip);
  push("Save / Load Slots", kActSlots);
  push("Dialogue Backlog", kActBacklog);
  if (pack_ && !pack_->chapters().empty()) {
    push("Chapters / Acts", kActChapters);
  }
  if (pack_ && pack_->assetCount() > 0) {
    push("CG Gallery", kActGallery);
  }
  push("Font & Display", kActFont);
  push("Restart Story", kActRestart);
  push("Title Screen", kActTitleScreen);
  push("Exit Story", kActExit);
}

void VnReaderActivity::openSlotMenu(UiMode returnTo) {
  returnMode_ = returnTo;
  mode_ = UiMode::kSlotMenu;
  slotSaveMode_ = (returnTo != UiMode::kStartMenu);
  confirmSlot_ = 0;
  overlayCursor_ = 0;
  overlayItems_.clear();
  overlaySelectable_.clear();
  overlayActions_.clear();
  slotThumbs_.resize(kSlotCount);

  for (int slot = 1; slot <= kSlotCount; ++slot) {
    std::string snip;
    const bool has = readSlotSnippet(slot, &snip);
    overlayItems_.push_back(has ? snip : "");
    overlaySelectable_.push_back(slotSaveMode_ || has);
    if (has) {
      vnthumb::load(slotPath(slot) + ".thm", slotThumbs_[static_cast<size_t>(slot - 1)]);
    } else {
      slotThumbs_[static_cast<size_t>(slot - 1)] = vnthumb::Thumb{};
    }
  }
}

void VnReaderActivity::openChapterMenu(UiMode returnTo) {
  returnMode_ = returnTo;
  mode_ = UiMode::kChapterMenu;
  overlayCursor_ = 0;
  overlayItems_.clear();
  overlaySelectable_.clear();
  overlayActions_.clear();
  if (pack_) {
    for (const auto& ch : pack_->chapters()) {
      overlayItems_.push_back(ch.name);
      overlaySelectable_.push_back(true);
    }
  }
}

void VnReaderActivity::openFontMenu(UiMode returnTo) {
  returnMode_ = returnTo;
  mode_ = UiMode::kFontMenu;
  overlayItems_.clear();
  overlaySelectable_.clear();

  std::string fam = "Lexend Deca";
  if (SETTINGS.sdFontFamilyName[0] != '\0') {
    fam = std::string("SD: ") + SETTINGS.sdFontFamilyName;
  } else if (SETTINGS.fontFamily == CrossPointSettings::BITTER) {
    fam = "Bitter";
  }
  overlayItems_.push_back("Font: " + fam);
  overlaySelectable_.push_back(true);

  char szBuf[32];
  std::snprintf(szBuf, sizeof(szBuf), "Size: %u pt", static_cast<unsigned>(SETTINGS.readerFontPointSize));
  overlayItems_.push_back(szBuf);
  overlaySelectable_.push_back(true);

  overlayItems_.push_back(std::string("Grayscale CGs: ") + (grayEnabled_ ? "On" : "Off"));
  overlaySelectable_.push_back(true);

  overlayItems_.push_back(std::string("Status Bar: ") + (statusBar_ ? "On" : "Off"));
  overlaySelectable_.push_back(true);

  if (overlayCursor_ >= static_cast<int>(overlayItems_.size())) overlayCursor_ = 0;
}

void VnReaderActivity::openBacklog(UiMode returnTo) {
  returnMode_ = returnTo;
  mode_ = UiMode::kBacklog;

  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const bool isLandscape = (renderer.getOrientation() == GfxRenderer::LandscapeCounterClockwise);
  const int rightMargin = isLandscape ? 58 : 24;
  const int bottomReserve = isLandscape ? 6 : kHintBarH;
  const int fontId = SETTINGS.getReaderFontId();
  const int lineH = std::max(14, renderer.getLineHeight(fontId) + 2);
  const int headerH = 44;
  const int maxW = std::max(80, W - 28 - rightMargin);
  backlogPerPage_ = static_cast<size_t>(std::max(1, (H - bottomReserve - headerH - 8) / lineH));

  if (history_.empty()) {
    backlogLines_ = {"(No dialogue history yet.)"};
  } else {
    wrapTextLines(history_, fontId, maxW, backlogLines_);
    if (backlogLines_.empty()) backlogLines_ = {"(No dialogue history yet.)"};
  }
  const size_t totalPages = (backlogLines_.size() + backlogPerPage_ - 1) / backlogPerPage_;
  backlogPage_ = totalPages ? (totalPages - 1) : 0;
}

void VnReaderActivity::closeOverlayToStory() {
  slotThumbs_.clear();
  slotThumbs_.shrink_to_fit();
  mode_ = UiMode::kStory;
  paintedAsset_ = -2;
  requestUpdate(true);
}

void VnReaderActivity::loop() {
  if (millis() < inputReadyAt_) return;

  if (!errMsg_.empty()) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
        mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      finish();
    }
    return;
  }

  using B = MappedInputManager::Button;

  // ---- Dialogue Backlog ---------------------------------------------------
  if (mode_ == UiMode::kBacklog) {
    const size_t totalPages =
        backlogLines_.empty() ? 1 : (backlogLines_.size() + backlogPerPage_ - 1) / backlogPerPage_;
    if (mappedInput.wasReleased(B::Back)) {
      if (returnMode_ == UiMode::kMenu) {
        openMainMenu();
        requestUpdate(true);
      } else {
        closeOverlayToStory();
      }
      return;
    }
    if (mappedInput.wasReleased(B::Confirm)) {
      closeOverlayToStory();
      return;
    }
    if (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack) ||
        mappedInput.wasReleased(B::Left)) {
      if (backlogPage_ > 0) {
        --backlogPage_;
        requestUpdate(true);
      }
      return;
    }
    if (mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageForward) ||
        mappedInput.wasReleased(B::Right)) {
      if (backlogPage_ + 1 < totalPages) {
        ++backlogPage_;
        requestUpdate(true);
      }
      return;
    }
    return;
  }

  // ---- CG Gallery mode ----------------------------------------------------
  if (mode_ == UiMode::kGallery) {
    const int n = pack_ ? static_cast<int>(pack_->assetCount()) : 0;
    if (mappedInput.wasReleased(B::Back)) {
      if (returnMode_ == UiMode::kStartMenu) {
        openStartMenu();
      } else {
        openMainMenu();
      }
      requestUpdate(true);
      return;
    }
    if (n > 0 && mappedInput.wasReleased(B::Left)) {
      galleryIdx_ = (galleryIdx_ - 10 + n * 10) % n;
      requestUpdate(true);
      return;
    }
    if (n > 0 && mappedInput.wasReleased(B::Right)) {
      galleryIdx_ = (galleryIdx_ + 10) % n;
      requestUpdate(true);
      return;
    }
    if (n > 0 && (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack))) {
      galleryIdx_ = (galleryIdx_ - 1 + n) % n;
      requestUpdate(true);
      return;
    }
    if (n > 0 && (mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageForward) ||
                  mappedInput.wasReleased(B::Confirm))) {
      galleryIdx_ = (galleryIdx_ + 1) % n;
      requestUpdate(true);
      return;
    }
    return;
  }

  // ---- Modal list overlays (Start Menu, Menu, Slots, Chapters, Font) -------
  if (mode_ != UiMode::kStory) {
    const int n = static_cast<int>(overlayItems_.size());
    if (mode_ == UiMode::kSlotMenu && returnMode_ != UiMode::kStartMenu && mappedInput.wasReleased(B::Left)) {
      slotSaveMode_ = !slotSaveMode_;
      for (int i = 0; i < n; ++i) {
        overlaySelectable_[static_cast<size_t>(i)] =
            slotSaveMode_ || !overlayItems_[static_cast<size_t>(i)].empty();
      }
      requestUpdate(true);
      return;
    }
    if (mappedInput.wasReleased(B::Back)) {
      if (mode_ == UiMode::kStartMenu) {
        finish();
      } else if (returnMode_ == UiMode::kStartMenu) {
        openStartMenu();
        requestUpdate(true);
      } else if (mode_ == UiMode::kMenu || returnMode_ == UiMode::kStory) {
        closeOverlayToStory();
      } else {
        openMainMenu();
        requestUpdate(true);
      }
      return;
    }
    if (mode_ == UiMode::kSlotMenu && returnMode_ != UiMode::kStartMenu && mappedInput.wasReleased(B::Left)) {
      slotSaveMode_ = !slotSaveMode_;
      confirmSlot_ = 0;
      for (int i = 0; i < n; ++i) {
        overlaySelectable_[static_cast<size_t>(i)] =
            slotSaveMode_ || !overlayItems_[static_cast<size_t>(i)].empty();
      }
      requestUpdate(true);
      return;
    }
    if (mode_ == UiMode::kSlotMenu && n > 0 && mappedInput.wasReleased(B::PageBack)) {
      const int perPage = (renderer.getOrientation() == GfxRenderer::LandscapeCounterClockwise) ? 4 : 3;
      confirmSlot_ = 0;
      overlayCursor_ = (overlayCursor_ - perPage + n) % n;
      requestUpdate(true);
      return;
    }
    if (mode_ == UiMode::kSlotMenu && n > 0 && mappedInput.wasReleased(B::PageForward)) {
      const int perPage = (renderer.getOrientation() == GfxRenderer::LandscapeCounterClockwise) ? 4 : 3;
      confirmSlot_ = 0;
      overlayCursor_ = (overlayCursor_ + perPage) % n;
      requestUpdate(true);
      return;
    }
    if (n > 0 && (mappedInput.wasReleased(B::Up) ||
                  (mode_ != UiMode::kSlotMenu && mappedInput.wasReleased(B::Left)) ||
                  (mode_ != UiMode::kSlotMenu && mappedInput.wasReleased(B::PageBack)))) {
      confirmSlot_ = 0;
      for (int s = 0; s < n; ++s) {
        overlayCursor_ = (overlayCursor_ - 1 + n) % n;
        if (overlaySelectable_[static_cast<size_t>(overlayCursor_)]) break;
      }
      requestUpdate(true);
      return;
    }
    if (n > 0 && (mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::Right) ||
                  (mode_ != UiMode::kSlotMenu && mappedInput.wasReleased(B::PageForward)))) {
      confirmSlot_ = 0;
      for (int s = 0; s < n; ++s) {
        overlayCursor_ = (overlayCursor_ + 1) % n;
        if (overlaySelectable_[static_cast<size_t>(overlayCursor_)]) break;
      }
      requestUpdate(true);
      return;
    }
    if (mappedInput.wasReleased(B::Confirm) && n > 0) {
      if (!overlaySelectable_[static_cast<size_t>(overlayCursor_)]) return;

      if (mode_ == UiMode::kStartMenu || mode_ == UiMode::kMenu) {
        const UiMode curMode = mode_;
        const uint8_t act = (static_cast<size_t>(overlayCursor_) < overlayActions_.size())
                                ? overlayActions_[static_cast<size_t>(overlayCursor_)]
                                : kActExit;
        switch (act) {
          case kActContinue:
            if (loadFromFile(savePath(), true)) {
              closeOverlayToStory();
            } else {
              toast_ = "No save found";
              openStartMenu();
              requestUpdate(true);
            }
            break;
          case kActNewGame:
          case kActRestart:
            resetStory();
            break;
          case kActResume:
            closeOverlayToStory();
            break;
          case kActSlots:
            openSlotMenu(curMode);
            requestUpdate(true);
            break;
          case kActChapters:
            openChapterMenu(curMode);
            requestUpdate(true);
            break;
          case kActBacklog:
            openBacklog(curMode);
            requestUpdate(true);
            break;
          case kActFont:
            overlayCursor_ = 0;
            openFontMenu(curMode);
            requestUpdate(true);
            break;
          case kActGallery:
            if (pack_ && pack_->assetCount() > 0) {
              returnMode_ = curMode;
              if (galleryIdx_ < 0 || galleryIdx_ >= static_cast<int>(pack_->assetCount())) galleryIdx_ = 0;
              paintedGalleryIdx_ = -2;
              mode_ = UiMode::kGallery;
              requestUpdate(true);
            }
            break;
          case kActQuickSave: {
            const bool ok = saveToFile(slotPath(1));
            if (ok) vnthumb::save(slotPath(1) + ".thm", pendingThumb_);
            toast_ = ok ? "Quick Saved Slot 1" : "Save failed";
            toastUntil_ = millis() + 2000;
            closeOverlayToStory();
            break;
          }
          case kActAutoSkip:
            autoSkip_ = !autoSkip_;
            lastAutoSkipAt_ = millis();
            closeOverlayToStory();
            break;
          case kActTitleScreen:
            saveToFile(savePath());
            openStartMenu();
            requestUpdate(true);
            break;
          default:
            finish();
            break;
        }
        return;
      }

      if (mode_ == UiMode::kChapterMenu) {
        if (pack_ && static_cast<size_t>(overlayCursor_) < pack_->chapters().size()) {
          jumpToChapter(pack_->chapters()[static_cast<size_t>(overlayCursor_)].pc);
        }
        return;
      }

      if (mode_ == UiMode::kFontMenu) {
        if (overlayCursor_ == 0) {
          SETTINGS.fontFamily = (SETTINGS.fontFamily + 1) % CrossPointSettings::FONT_FAMILY_COUNT;
          SETTINGS.sdFontFamilyName[0] = '\0';
          SETTINGS.saveToFile();
        } else if (overlayCursor_ == 1) {
          SETTINGS.changeReaderFontSize(true, FontSizeStepMode::Wrap);
          SETTINGS.saveToFile();
        } else if (overlayCursor_ == 2) {
          grayEnabled_ = !grayEnabled_;
        } else if (overlayCursor_ == 3) {
          statusBar_ = !statusBar_;
        }
        {
          HalFile cfg;
          if (Storage.openFileForWrite("VN1", "/.crosspoint/vn1.cfg", cfg)) {
            const uint8_t buf[6] = {'V', '1', 'C', 1, static_cast<uint8_t>(grayEnabled_ ? 1 : 0),
                                    static_cast<uint8_t>(statusBar_ ? 1 : 0)};
            cfg.write(buf, sizeof(buf));
            cfg.close();
          }
        }
        layoutPages();
        if (page_ * linesPerPage_ >= lines_.size() && !lines_.empty()) {
          page_ = (lines_.size() - 1) / linesPerPage_;
        }
        openFontMenu(returnMode_);
        requestUpdate(true);
        return;
      }

      if (mode_ == UiMode::kSlotMenu) {
        const int slot = overlayCursor_ + 1;
        if (slotSaveMode_) {
          const bool hasExisting = !overlayItems_[static_cast<size_t>(overlayCursor_)].empty();
          if (hasExisting && confirmSlot_ != slot) {
            confirmSlot_ = slot;
            requestUpdate(true);
            return;
          }
          confirmSlot_ = 0;
          const bool ok = saveToFile(slotPath(slot));
          if (ok) vnthumb::save(slotPath(slot) + ".thm", pendingThumb_);
          toast_ = ok ? ("Saved Slot " + std::to_string(slot)) : "Save failed";
          toastUntil_ = millis() + 2000;
          closeOverlayToStory();
        } else {
          if (loadFromFile(slotPath(slot), true)) {
            toast_ = "Loaded Slot " + std::to_string(slot);
            toastUntil_ = millis() + 2000;
            closeOverlayToStory();
          } else {
            toast_ = "Load failed";
            toastUntil_ = millis() + 2000;
            openSlotMenu(returnMode_);
            requestUpdate(true);
          }
        }
        return;
      }
    }
    return;
  }

  // ---- Hide UI (pure full-bleed CG inspection) ----------------------------
  if (hideUi_) {
    if (mappedInput.wasReleased(B::Left) || mappedInput.wasReleased(B::Back) ||
        mappedInput.wasReleased(B::Confirm)) {
      hideUi_ = false;
      paintedAsset_ = -2;
      requestUpdate(true);
    }
    return;
  }

  // ---- Auto-dismiss toast -------------------------------------------------
  if (!toast_.empty() && toastUntil_ != 0 && millis() >= toastUntil_) {
    toast_.clear();
    toastUntil_ = 0;
    requestUpdate(false);
  }

  // ---- Auto-Skip (Fast-Forward) -------------------------------------------
  if (autoSkip_) {
    if (finished_ || ev_.kind == vnp::Event::kMenu) {
      autoSkip_ = false;
    } else if (mappedInput.wasReleased(B::Back) || mappedInput.wasReleased(B::Left) ||
               mappedInput.wasReleased(B::Right) || mappedInput.wasReleased(B::Up) ||
               mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageBack) ||
               mappedInput.wasReleased(B::PageForward) || mappedInput.wasReleased(B::Confirm)) {
      autoSkip_ = false;
      requestUpdate(true);
      return;
    } else if (millis() - lastAutoSkipAt_ >= 1200) {
      lastAutoSkipAt_ = millis();
      const size_t totalPages = lines_.empty() ? 1 : (lines_.size() + linesPerPage_ - 1) / linesPerPage_;
      if (page_ + 1 < totalPages) {
        ++page_;
      } else {
        advanceVm(true);
      }
      requestUpdate(true);
      return;
    }
  }

  // ---- Story mode 1-tap 4-front-button shortcuts --------------------------
  if (mappedInput.wasReleased(B::Back)) {
    toast_.clear();
    openMainMenu();
    requestUpdate(true);
    return;
  }
  if (mappedInput.wasReleased(B::Left)) {
    toast_.clear();
    hideUi_ = true;
    paintedAsset_ = -2;
    requestUpdate(true);
    return;
  }
  if (mappedInput.wasReleased(B::Right)) {
    toast_.clear();
    overlayCursor_ = 0;
    openFontMenu(UiMode::kStory);
    requestUpdate(true);
    return;
  }

  if (finished_) {
    if (mappedInput.wasReleased(B::Confirm)) {
      finish();
    }
    return;
  }

  if (ev_.kind == vnp::Event::kMenu) {
    const int n = static_cast<int>(ev_.choices.size());
    if (n > 0) {
      if (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack)) {
        toast_.clear();
        menuIndex_ = (menuIndex_ - 1 + n) % n;
        requestUpdate(true);
        return;
      }
      if (mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageForward)) {
        toast_.clear();
        menuIndex_ = (menuIndex_ + 1) % n;
        requestUpdate(true);
        return;
      }
      if (mappedInput.wasReleased(B::Confirm)) {
        toast_.clear();
        chooseItem(menuIndex_);
        return;
      }
    }
    return;
  }

  const size_t totalPages = lines_.empty() ? 1 : (lines_.size() + linesPerPage_ - 1) / linesPerPage_;
  if (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack)) {
    toast_.clear();
    if (page_ > 0) {
      --page_;
      requestUpdate(true);
    }
    return;
  }
  if (mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageForward) ||
      mappedInput.wasReleased(B::Confirm)) {
    toast_.clear();
    if (page_ + 1 < totalPages) {
      ++page_;
      requestUpdate(true);
    } else {
      advanceVm(true);
      requestUpdate(true);
    }
  }
}

void VnReaderActivity::drawButtonBar(const char* back, const char* confirm, const char* prev, const char* next) {
  const auto labels = mappedInput.mapLabels(back, confirm, prev, next);
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void VnReaderActivity::clearHintStrip(int w, int h) const {
  if (renderer.getOrientation() == GfxRenderer::LandscapeCounterClockwise) {
    renderer.fillRect(w - 48, 0, 48, h, false);
  } else {
    renderer.fillRect(0, h - kHintBarH, w, kHintBarH, false);
  }
}

void VnReaderActivity::drawStoryBand() {
  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const bool isLandscape = (renderer.getOrientation() == GfxRenderer::LandscapeCounterClockwise);
  const int rightMargin = isLandscape ? 58 : 24;
  const int bottomReserve = isLandscape ? 6 : kHintBarH;
  const int bandH = (pack_ && pack_->bandH()) ? pack_->bandH() : 156;
  const int bandY = (pack_ && pack_->bandH()) ? pack_->bandY() : (H - bandH);
  const int bandEnd = H;

  renderer.fillRect(0, bandY, W, bandEnd - bandY, false);
  renderer.fillRect(0, bandY, W, 2, true);

  const int fontId = SETTINGS.getReaderFontId();
  const int lineH = std::max(14, renderer.getLineHeight(fontId) + 2);
  const int marginX = 24;
  const int contentBottom = std::min(bandY + bandH, H - bottomReserve) - 4;
  int y = bandY + 8;

  if (!speaker_.empty()) {
    renderer.ensureSdCardFontReady(fontId, speaker_.c_str(), 0x02);
    const int pillH = lineH + 8;
    const int pillY = std::max(4, bandY - pillH + 2);
    const int pillW =
        std::min(W - marginX - rightMargin, renderer.getTextWidth(fontId, speaker_.c_str(), EpdFontFamily::BOLD) + 24);
    renderer.fillRect(marginX, pillY, pillW, pillH, true);
    renderer.drawText(fontId, marginX + 12, pillY + 4,
                      renderer.truncatedText(fontId, speaker_.c_str(), pillW - 24, EpdFontFamily::BOLD).c_str(),
                      false, EpdFontFamily::BOLD);
  }

  if (ev_.kind == vnp::Event::kMenu && !ev_.choices.empty()) {
    if (!text_.empty()) {
      renderer.ensureSdCardFontReady(fontId, text_.c_str(), 0x02);
      renderer.drawText(fontId, marginX, y,
                        renderer.truncatedText(fontId, text_.c_str(), W - marginX - rightMargin).c_str(), true,
                        EpdFontFamily::BOLD);
      y += lineH + 4;
    }
    const int n = static_cast<int>(ev_.choices.size());
    const int rowH = std::max(lineH + 6, 26);
    const int maxRows = std::max(1, (contentBottom - y) / rowH);
    int startIdx = 0;
    if (menuIndex_ >= maxRows) {
      startIdx = std::min(n - maxRows, menuIndex_ - maxRows + 1);
    }
    for (int i = 0; i < maxRows && startIdx + i < n; ++i) {
      const int idx = startIdx + i;
      const int ry = y + i * rowH;
      const int rw = W - marginX - rightMargin;
      const bool sel = (idx == menuIndex_);
      const std::string choiceTxt = pack_->readString(ev_.choices[static_cast<size_t>(idx)].text);
      const char* txt = choiceTxt.c_str();
      renderer.ensureSdCardFontReady(fontId, txt);
      if (sel) {
        renderer.fillRect(marginX, ry, rw, rowH - 4, true);
        renderer.drawText(fontId, marginX + 10, ry + 3,
                          renderer.truncatedText(fontId, txt, rw - 20).c_str(), false, EpdFontFamily::BOLD);
      } else {
        renderer.drawRect(marginX, ry, rw, rowH - 4, true);
        renderer.drawText(fontId, marginX + 10, ry + 3,
                          renderer.truncatedText(fontId, txt, rw - 20).c_str(), true, EpdFontFamily::REGULAR);
      }
    }
    drawButtonBar("Menu", "Select", "Hide UI", "Font");
  } else {
    const size_t start = page_ * linesPerPage_;
    const size_t end = std::min(lines_.size(), start + linesPerPage_);
    for (size_t i = start; i < end; ++i) {
      if (!lines_[i].empty()) {
        drawStyledLine(renderer, fontId, marginX, y, lines_[i], true);
      }
      y += lineH;
    }
    const std::string& badge = !toast_.empty() ? toast_ : (autoSkip_ ? std::string("AUTO") : std::string());
    if (!badge.empty()) {
      const int toastW = std::min(220, W - marginX - rightMargin);
      const int toastX = W - rightMargin - toastW;
      const int toastY = bandY + 6;
      renderer.fillRect(toastX, toastY, toastW, 24, true);
      renderer.drawText(UI_10_FONT_ID, toastX + 10, toastY + 4, badge.c_str(), false, EpdFontFamily::BOLD);
    }
    if (!finished_) {
      const size_t totalPages = lines_.empty() ? 1 : (lines_.size() + linesPerPage_ - 1) / linesPerPage_;
      char pg[16];
      if (totalPages > 1) {
        std::snprintf(pg, sizeof(pg), "%u/%u >", static_cast<unsigned>(page_ + 1),
                      static_cast<unsigned>(totalPages));
      } else {
        std::snprintf(pg, sizeof(pg), ">");
      }
      const int pw = renderer.getTextWidth(UI_10_FONT_ID, pg, EpdFontFamily::BOLD);
      renderer.drawText(UI_10_FONT_ID, W - rightMargin - pw, contentBottom - 16, pg, true, EpdFontFamily::BOLD);
    }
    drawButtonBar("Menu", finished_ ? "Exit" : "Next", "Hide UI", "Font");
  }
}

void VnReaderActivity::paintStartMenu() {
  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const bool isLandscape = (renderer.getOrientation() == GfxRenderer::LandscapeCounterClockwise);
  const int rightMargin = isLandscape ? 58 : 24;
  const int bottomReserve = isLandscape ? 6 : kHintBarH;
  const int n = static_cast<int>(overlayItems_.size());

  const std::string titleStr = (pack_ && !pack_->title().empty()) ? pack_->title() : std::string("Visual Novel");
  const int titleIdx = pack_ ? pack_->titleAsset() : -1;
  vnp::Asset titleAsset{};
  const bool hasTitleArt = pack_ && titleIdx >= 0 && pack_->readAsset(static_cast<size_t>(titleIdx), titleAsset);

  const int rowH = 36;
  const int headerH = 44;
  const int maxBoxH = H - bottomReserve - 24;
  const int maxVisible = std::max(1, (maxBoxH - headerH - 16) / rowH);
  const int shown = std::min(n, maxVisible);
  const int boxW = hasTitleArt ? std::min(345, W - 40 - rightMargin) : std::min(440, W - 48 - rightMargin);
  const int boxH = headerH + shown * rowH + 16;
  const int boxX = hasTitleArt ? std::max(16, W - rightMargin - boxW - 12)
                               : std::max(16, (W - rightMargin - boxW) / 2);
  const int boxY = std::max(12, (H - bottomReserve - boxH) / 2);

  auto drawMenuCard = [&]() {
    renderer.fillRect(boxX, boxY, boxW, boxH, false);
    renderer.drawRect(boxX, boxY, boxW, boxH, true);
    renderer.drawRect(boxX + 1, boxY + 1, boxW - 2, boxH - 2, true);
    const std::string t = renderer.truncatedText(UI_12_FONT_ID, titleStr.c_str(), boxW - 28, EpdFontFamily::BOLD);
    renderer.drawText(UI_12_FONT_ID, boxX + 14, boxY + 10, t.c_str(), true, EpdFontFamily::BOLD);
    renderer.fillRect(boxX + 12, boxY + headerH - 2, boxW - 24, 1, true);

    int startIdx = 0;
    if (overlayCursor_ >= shown) {
      startIdx = std::min(n - shown, overlayCursor_ - shown + 1);
    }
    for (int i = 0; i < shown && startIdx + i < n; ++i) {
      const int idx = startIdx + i;
      const int ry = boxY + headerH + 6 + i * rowH;
      const int rx = boxX + 14;
      const int rw = boxW - 28;
      const bool sel = (idx == overlayCursor_);
      const std::string txt =
          renderer.truncatedText(UI_10_FONT_ID, overlayItems_[static_cast<size_t>(idx)].c_str(), rw - 20);
      if (sel) {
        renderer.fillRect(rx, ry, rw, rowH - 6, true);
        renderer.drawText(UI_10_FONT_ID, rx + 10, ry + 5, txt.c_str(), false, EpdFontFamily::BOLD);
      } else {
        renderer.drawRect(rx, ry, rw, rowH - 6, true);
        renderer.drawText(UI_10_FONT_ID, rx + 10, ry + 5, txt.c_str(), true, EpdFontFamily::REGULAR);
      }
    }
    clearHintStrip(W, H);
    drawButtonBar("Exit", "Select", "Up", "Down");
  };

  if (!hasTitleArt) {
    renderer.clearScreen(0xFF);
    clearHintStrip(W, H);
    drawMenuCard();
    renderer.displayBuffer(paintedStartArt_ ? HalDisplay::FAST_REFRESH : HalDisplay::HALF_REFRESH);
    paintedStartArt_ = true;
    return;
  }

  if (paintedStartArt_) {
    drawMenuCard();
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
    return;
  }

  const bool useGray = grayEnabled_ && titleAsset.format == 2;
  std::vector<uint8_t> p0Cache;
  bool haveP0 = false;
  if (useGray && !renderer.supportsAbsoluteGrayscale()) {
    haveP0 = pack_->readPlane0Blob(static_cast<size_t>(titleIdx), p0Cache, 49152);
  }

  renderer.clearScreen(0xFF);
  std::string err;
  auto drawTitleRow = [&](int y, const uint8_t* row, uint16_t w) { renderer.drawImage(row, 0, y, w, 1); };
  if (haveP0) {
    pack_->decodePackBitsRows(p0Cache.data(), p0Cache.size(), titleAsset.w, titleAsset.h, drawTitleRow, &err);
  } else {
    pack_->decodeAssetRows(static_cast<size_t>(titleIdx), drawTitleRow, &err, 0);
  }
  drawMenuCard();

  if (useGray) {
    std::string gerr;
    if (renderer.supportsAbsoluteGrayscale()) {
      if (renderer.supportsDirectGrayscale()) {
        renderer.displayDirectGrayscaleBase(HalDisplay::HALF_REFRESH);
      } else {
        renderer.displayAbsoluteGrayscaleBase(HalDisplay::HALF_REFRESH);
      }
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
      renderer.clearScreen(0xFF);
      pack_->decodeAssetRowsAbsolute(
          static_cast<size_t>(titleIdx), 1,
          [&](int rowY, const uint8_t* row, uint16_t w) { renderer.drawImage(row, 0, rowY, w, 1); }, &gerr);
      drawMenuCard();
      renderer.copyGrayscaleLsbBuffers();

      renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
      renderer.clearScreen(0xFF);
      pack_->decodeAssetRowsAbsolute(
          static_cast<size_t>(titleIdx), 2,
          [&](int rowY, const uint8_t* row, uint16_t w) { renderer.drawImage(row, 0, rowY, w, 1); }, &gerr);
      drawMenuCard();
      renderer.copyGrayscaleMsbBuffers();
    } else {
      renderer.displayBuffer(HalDisplay::HALF_REFRESH);
      renderer.preconditionGrayscale();

      renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
      renderer.clearScreen(0x00);
      pack_->decodeAssetRows(
          static_cast<size_t>(titleIdx),
          [&](int rowY, const uint8_t* row, uint16_t w) { renderer.drawImage(row, 0, rowY, w, 1); }, &gerr, 1);
      renderer.fillRect(boxX, boxY, boxW, boxH, false);
      if (isLandscape) renderer.fillRect(W - 48, 0, 48, H, false);
      else renderer.fillRect(0, H - kHintBarH, W, kHintBarH, false);
      renderer.copyGrayscaleLsbBuffers();

      renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
      renderer.clearScreen(0x00);
      pack_->decodeAssetRows(
          static_cast<size_t>(titleIdx),
          [&](int rowY, const uint8_t* row, uint16_t w) { renderer.drawImage(row, 0, rowY, w, 1); }, &gerr, 2);
      renderer.fillRect(boxX, boxY, boxW, boxH, false);
      if (isLandscape) renderer.fillRect(W - 48, 0, 48, H, false);
      else renderer.fillRect(0, H - kHintBarH, W, kHintBarH, false);
      renderer.copyGrayscaleMsbBuffers();
    }

    renderer.displayGrayBuffer();
    renderer.setRenderMode(GfxRenderer::BW);

    renderer.clearScreen(0xFF);
    if (haveP0) {
      pack_->decodePackBitsRows(p0Cache.data(), p0Cache.size(), titleAsset.w, titleAsset.h, drawTitleRow, &err);
    } else {
      pack_->decodeAssetRows(static_cast<size_t>(titleIdx), drawTitleRow, &err, 0);
    }
    drawMenuCard();
    renderer.cleanupGrayscaleWithFrameBuffer();
  } else {
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
  }
  paintedStartArt_ = true;
}

void VnReaderActivity::paintOverlayList(const char* title, const char* bBack, const char* bConfirm,
                                        const char* bPrev, const char* bNext) {
  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const bool isLandscape = (renderer.getOrientation() == GfxRenderer::LandscapeCounterClockwise);
  const int rightMargin = isLandscape ? 58 : 24;
  const int bottomReserve = isLandscape ? 6 : kHintBarH;
  const int n = static_cast<int>(overlayItems_.size());

  const int rowH = 34;
  const int headerH = 38;
  const int maxBoxH = H - bottomReserve - 24;
  const int maxVisible = std::max(1, (maxBoxH - headerH - 16) / rowH);
  const int shown = std::min(n, maxVisible);
  const int boxW = std::min(460, W - 36 - rightMargin);
  const int boxH = headerH + shown * rowH + 16;
  const int boxX = std::max(16, (W - rightMargin - boxW) / 2);
  const int boxY = std::max(12, (H - bottomReserve - boxH) / 2);

  renderer.fillRect(boxX, boxY, boxW, boxH, false);
  renderer.drawRect(boxX, boxY, boxW, boxH, true);
  renderer.drawRect(boxX + 1, boxY + 1, boxW - 2, boxH - 2, true);
  renderer.drawText(UI_12_FONT_ID, boxX + 16, boxY + 8, title, true, EpdFontFamily::BOLD);
  renderer.fillRect(boxX + 12, boxY + headerH - 2, boxW - 24, 1, true);

  int startIdx = 0;
  if (overlayCursor_ >= shown) {
    startIdx = std::min(n - shown, overlayCursor_ - shown + 1);
  }
  for (int i = 0; i < shown && startIdx + i < n; ++i) {
    const int idx = startIdx + i;
    const int ry = boxY + headerH + 6 + i * rowH;
    const int rx = boxX + 14;
    const int rw = boxW - 28;
    const bool sel = (idx == overlayCursor_);
    const std::string txt = renderer.truncatedText(UI_10_FONT_ID, overlayItems_[static_cast<size_t>(idx)].c_str(),
                                                   rw - 20);
    if (sel) {
      renderer.fillRect(rx, ry, rw, rowH - 5, true);
      renderer.drawText(UI_10_FONT_ID, rx + 10, ry + 5, txt.c_str(), false, EpdFontFamily::BOLD);
    } else {
      renderer.drawRect(rx, ry, rw, rowH - 5, true);
      renderer.drawText(UI_10_FONT_ID, rx + 10, ry + 5, txt.c_str(), true, EpdFontFamily::REGULAR);
    }
  }

  clearHintStrip(W, H);
  drawButtonBar(bBack, bConfirm, bPrev, bNext);
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void VnReaderActivity::paintBacklog() {
  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const bool isLandscape = (renderer.getOrientation() == GfxRenderer::LandscapeCounterClockwise);
  const int rightMargin = isLandscape ? 58 : 24;
  const int fontId = SETTINGS.getReaderFontId();
  const int lineH = std::max(14, renderer.getLineHeight(fontId) + 2);
  const size_t totalPages =
      backlogLines_.empty() ? 1 : (backlogLines_.size() + backlogPerPage_ - 1) / backlogPerPage_;

  renderer.clearScreen(0xFF);
  char hdr[48];
  std::snprintf(hdr, sizeof(hdr), "Dialogue Backlog (%u/%u)",
                static_cast<unsigned>(backlogPage_ + 1), static_cast<unsigned>(totalPages));
  renderer.drawText(UI_12_FONT_ID, 24, 10, hdr, true, EpdFontFamily::BOLD);
  renderer.fillRect(24, 38, W - 24 - rightMargin, 2, true);

  int y = 46;
  const size_t start = backlogPage_ * backlogPerPage_;
  const size_t end = std::min(backlogLines_.size(), start + backlogPerPage_);
  for (size_t i = start; i < end; ++i) {
    if (!backlogLines_[i].empty()) {
      drawStyledLine(renderer, fontId, 24, y, backlogLines_[i], true);
    }
    y += lineH;
  }

  clearHintStrip(W, H);
  drawButtonBar("Back", "Close", "Prev", "Next");
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void VnReaderActivity::paintGallery() {
  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const int n = pack_ ? static_cast<int>(pack_->assetCount()) : 0;
  renderer.clearScreen(0xFF);
  if (n <= 0) {
    renderer.drawCenteredText(UI_12_FONT_ID, H / 2 - 12, "No CGs in pack", true, EpdFontFamily::BOLD);
    drawButtonBar("Back", "", "", "");
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
    return;
  }
  if (galleryIdx_ < 0 || galleryIdx_ >= n) galleryIdx_ = 0;

  vnp::Asset asset{};
  const bool hasAsset = pack_->readAsset(static_cast<size_t>(galleryIdx_), asset);
  const bool useGray = grayEnabled_ && hasAsset && asset.format == 2;
  auto drawRow = [&](int rowY, const uint8_t* row, uint16_t w) { renderer.drawImage(row, 0, rowY, w, 1); };
  std::string err;
  if (hasAsset) {
    pack_->decodeAssetRows(static_cast<size_t>(galleryIdx_), drawRow, &err, 0);
  }
  char badge[40];
  std::snprintf(badge, sizeof(badge), "CG %d / %d", galleryIdx_ + 1, n);
  renderer.fillRect(12, 12, 130, 26, true);
  renderer.drawText(UI_10_FONT_ID, 22, 17, badge, false, EpdFontFamily::BOLD);
  drawButtonBar("Back", "Next", "-10", "+10");

  if (useGray && galleryIdx_ != paintedGalleryIdx_) {
    std::vector<uint8_t> p0Cache;
    bool haveP0 = false;
    if (!renderer.supportsAbsoluteGrayscale()) {
      haveP0 = pack_->readPlane0Blob(static_cast<size_t>(galleryIdx_), p0Cache, 49152);
    }
    if (renderer.supportsAbsoluteGrayscale()) {
      if (renderer.supportsDirectGrayscale()) {
        renderer.displayDirectGrayscaleBase(HalDisplay::HALF_REFRESH);
      } else {
        renderer.displayAbsoluteGrayscaleBase(HalDisplay::HALF_REFRESH);
      }
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
      renderer.clearScreen(0xFF);
      pack_->decodeAssetRowsAbsolute(static_cast<size_t>(galleryIdx_), 1, drawRow, &err);
      renderer.copyGrayscaleLsbBuffers();
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
      renderer.clearScreen(0xFF);
      pack_->decodeAssetRowsAbsolute(static_cast<size_t>(galleryIdx_), 2, drawRow, &err);
      renderer.copyGrayscaleMsbBuffers();
    } else {
      renderer.displayBuffer(HalDisplay::HALF_REFRESH);
      renderer.preconditionGrayscale();
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
      renderer.clearScreen(0x00);
      pack_->decodeAssetRows(static_cast<size_t>(galleryIdx_), drawRow, &err, 1);
      renderer.copyGrayscaleLsbBuffers();
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
      renderer.clearScreen(0x00);
      pack_->decodeAssetRows(static_cast<size_t>(galleryIdx_), drawRow, &err, 2);
      renderer.copyGrayscaleMsbBuffers();
    }
    renderer.displayGrayBuffer();
    renderer.setRenderMode(GfxRenderer::BW);
    renderer.clearScreen(0xFF);
    if (haveP0) {
      pack_->decodePackBitsRows(p0Cache.data(), p0Cache.size(), asset.w, asset.h, drawRow, &err);
    } else {
      pack_->decodeAssetRows(static_cast<size_t>(galleryIdx_), drawRow, &err, 0);
    }
    renderer.fillRect(12, 12, 130, 26, true);
    renderer.drawText(UI_10_FONT_ID, 22, 17, badge, false, EpdFontFamily::BOLD);
    drawButtonBar("Back", "Next", "-10", "+10");
    renderer.cleanupGrayscaleWithFrameBuffer();
  } else {
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
  }
  paintedGalleryIdx_ = galleryIdx_;
}

void VnReaderActivity::paintSlotMenu() {
  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const bool isLandscape = (renderer.getOrientation() == GfxRenderer::LandscapeCounterClockwise);
  const int rightMargin = isLandscape ? 58 : 20;
  const int bottomReserve = isLandscape ? 8 : kHintBarH;
  const int marginX = 20;
  const int cols = isLandscape ? 2 : 1;
  const int rows = isLandscape ? 2 : 3;
  const int perPage = cols * rows;
  const int totalPages = (kSlotCount + perPage - 1) / perPage;
  const int pageIdx = std::max(0, std::min(totalPages - 1, overlayCursor_ / perPage));
  const int startSlot = pageIdx * perPage;

  renderer.clearScreen(0xFF);
  char hdr[64];
  std::snprintf(hdr, sizeof(hdr), "%s Slots (Page %d/%d)", slotSaveMode_ ? "Save" : "Load", pageIdx + 1, totalPages);
  renderer.drawText(UI_12_FONT_ID, marginX, 6, hdr, true, EpdFontFamily::BOLD);
  renderer.fillRect(marginX, 42, W - marginX - rightMargin, 2, true);

  const int availW = W - marginX - rightMargin;
  const int availH = H - bottomReserve - 54;
  const int gapX = 12;
  const int gapY = 10;
  const int cardW = (availW - (cols - 1) * gapX) / cols;
  const int cardH = (availH - (rows - 1) * gapY) / rows;

  for (int i = 0; i < perPage && startSlot + i < kSlotCount; ++i) {
    const int idx = startSlot + i;
    const int col = i % cols;
    const int row = i / cols;
    const int cx = marginX + col * (cardW + gapX);
    const int cy = 50 + row * (cardH + gapY);
    const bool sel = (idx == overlayCursor_);
    const std::string& snip = overlayItems_[static_cast<size_t>(idx)];
    const bool has = !snip.empty();

    renderer.fillRect(cx, cy, cardW, cardH, false);
    if (sel) {
      renderer.drawRect(cx, cy, cardW, cardH, true);
      renderer.drawRect(cx + 1, cy + 1, cardW - 2, cardH - 2, true);
      renderer.drawRect(cx + 2, cy + 2, cardW - 4, cardH - 4, true);
    } else {
      renderer.drawRect(cx, cy, cardW, cardH, true);
    }

    const int hdrH = 32;
    const int thumbW = isLandscape ? 120 : 72;
    const int thumbH = isLandscape ? 72 : 120;
    const int tx = cx + 10;
    const int ty = isLandscape ? (cy + hdrH + 10) : (cy + hdrH + std::max(6, (cardH - hdrH - thumbH) / 2));
    if (static_cast<size_t>(idx) < slotThumbs_.size() && slotThumbs_[static_cast<size_t>(idx)].w > 0) {
      vnthumb::draw(renderer, tx, ty, slotThumbs_[static_cast<size_t>(idx)], false);
    } else {
      renderer.drawRect(tx, ty, thumbW, thumbH, true);
      const char* emptyLbl = has ? "Saved" : "Empty";
      const int ew = renderer.getTextWidth(UI_10_FONT_ID, emptyLbl);
      renderer.drawText(UI_10_FONT_ID, tx + std::max(2, (thumbW - ew) / 2), ty + thumbH / 2 - 7, emptyLbl, true);
    }

    // Card header bar (inverted when selected for crisp low-ghosting contrast)
    if (sel) {
      renderer.fillRect(cx + 2, cy + 2, cardW - 4, hdrH, true);
    } else {
      renderer.fillRect(cx + 1, cy + hdrH, cardW - 2, 1, true);
    }
    char label[48];
    if (confirmSlot_ == idx + 1) {
      std::snprintf(label, sizeof(label), "Overwrite Slot %d? Press Save", idx + 1);
    } else {
      std::snprintf(label, sizeof(label), idx == 0 ? "Slot 1 (Quick)" : "Slot %d", idx + 1);
    }
    renderer.drawText(UI_10_FONT_ID, cx + 10, cy + 6, label, !sel, EpdFontFamily::BOLD);

    const int infoX = tx + thumbW + 12;
    const int infoW = std::max(40, cx + cardW - infoX - 10);
    std::vector<std::string> snipLines;
    wrapTextLines(has ? snip : std::string("(empty slot)"), UI_10_FONT_ID, infoW, snipLines);
    const int lineH = std::max(14, renderer.getLineHeight(UI_10_FONT_ID) + 2);
    int ly = cy + hdrH + 10;
    for (size_t li = 0; li < snipLines.size() && ly + lineH <= cy + cardH - 6; ++li) {
      renderer.drawText(UI_10_FONT_ID, infoX, ly, snipLines[li].c_str(), true);
      ly += lineH;
    }
  }

  clearHintStrip(W, H);
  drawButtonBar("Back", slotSaveMode_ ? "Save" : "Load",
                returnMode_ != UiMode::kStartMenu ? (slotSaveMode_ ? "-> Load" : "-> Save") : "Prev", "Next");
  renderer.displayBuffer(HalDisplay::HALF_REFRESH);
}

void VnReaderActivity::render(RenderLock&&) {
  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();

  if (!errMsg_.empty()) {
    renderer.clearScreen(0xFF);
    renderer.drawCenteredText(UI_12_FONT_ID, H / 2 - 20, "Error opening VN pack", true, EpdFontFamily::BOLD);
    renderer.drawCenteredText(UI_10_FONT_ID, H / 2 + 8, errMsg_.c_str(), true);
    drawButtonBar("Back", "Exit", "", "");
    renderer.displayBuffer(HalDisplay::HALF_REFRESH);
    return;
  }

  if (mode_ == UiMode::kStartMenu) {
    paintStartMenu();
    return;
  }
  if (mode_ == UiMode::kMenu) {
    paintOverlayList("Visual Novel Menu", "Back", "Select", "Up", "Down");
    return;
  }
  if (mode_ == UiMode::kSlotMenu) {
    paintSlotMenu();
    return;
  }
  if (mode_ == UiMode::kChapterMenu) {
    paintOverlayList("Chapters / Acts", "Back", "Jump", "Up", "Down");
    return;
  }
  if (mode_ == UiMode::kFontMenu) {
    paintOverlayList("Font & Display", "Back", "Toggle", "Up", "Down");
    return;
  }
  if (mode_ == UiMode::kBacklog) {
    paintBacklog();
    return;
  }
  if (mode_ == UiMode::kGallery) {
    paintGallery();
    return;
  }

  const int bandH = (pack_ && pack_->bandH()) ? pack_->bandH() : 156;
  const int bandY = (pack_ && pack_->bandH()) ? pack_->bandY() : (H - bandH);
  const bool artChanged = (loadedAsset_ != paintedAsset_);
  vnp::Asset curAsset{};
  const bool hasValidAsset =
      pack_ && loadedAsset_ >= 0 && pack_->readAsset(static_cast<size_t>(loadedAsset_), curAsset);

  const bool useGray = artChanged && grayEnabled_ && hasValidAsset && curAsset.format == 2;
  std::vector<uint8_t> p0Cache;
  bool haveP0 = false;
  if (useGray && !renderer.supportsAbsoluteGrayscale()) {
    haveP0 = pack_->readPlane0Blob(static_cast<size_t>(loadedAsset_), p0Cache, 49152);
  }

  auto drawStoryRow = [&](int rowY, const uint8_t* row, uint16_t w) {
    renderer.drawImage(row, 0, rowY, w, 1);
  };
  if (artChanged) {
    renderer.clearScreen(0xFF);
    if (hasValidAsset) {
      std::string err;
      const bool ok = haveP0
                          ? pack_->decodePackBitsRows(p0Cache.data(), p0Cache.size(), curAsset.w,
                                                      curAsset.h, drawStoryRow, &err)
                          : pack_->decodeAssetRows(static_cast<size_t>(loadedAsset_), drawStoryRow, &err, 0);
      if (!ok) {
        logf("decode plane 0 err: %s", err.c_str());
      }
    }
  }

  if (!hideUi_) {
    drawStoryBand();
    if (statusBar_) {
      renderer.fillRect(0, 0, W, 26, false);
      renderer.fillRect(0, 26, W, 1, true);
      GUI.drawDisplayStatusBar(renderer, UITheme::getHeaderRect(renderer, 0).y);
    }
  }

  if (useGray) {
    std::string gerr;
    if (renderer.supportsAbsoluteGrayscale()) {
      // Absolute grayscale path (X3 hardware)
      if (renderer.supportsDirectGrayscale()) {
        renderer.displayDirectGrayscaleBase(HalDisplay::HALF_REFRESH);
      } else {
        renderer.displayAbsoluteGrayscaleBase(HalDisplay::HALF_REFRESH);
      }
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
      renderer.clearScreen(0xFF);
      pack_->decodeAssetRowsAbsolute(
          static_cast<size_t>(loadedAsset_), 1,
          [&](int rowY, const uint8_t* row, uint16_t w) {
            if (hideUi_ || rowY < bandY) renderer.drawImage(row, 0, rowY, w, 1);
          },
          &gerr);
      if (!hideUi_) drawStoryBand();
      renderer.copyGrayscaleLsbBuffers();

      renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
      renderer.clearScreen(0xFF);
      pack_->decodeAssetRowsAbsolute(
          static_cast<size_t>(loadedAsset_), 2,
          [&](int rowY, const uint8_t* row, uint16_t w) {
            if (hideUi_ || rowY < bandY) renderer.drawImage(row, 0, rowY, w, 1);
          },
          &gerr);
      if (!hideUi_) drawStoryBand();
      renderer.copyGrayscaleMsbBuffers();
    } else {
      // Differential grayscale path (X4 hardware & Simulator)
      renderer.displayBuffer(HalDisplay::HALF_REFRESH);
      renderer.preconditionGrayscale();

      renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
      renderer.clearScreen(0x00);
      pack_->decodeAssetRows(
          static_cast<size_t>(loadedAsset_),
          [&](int rowY, const uint8_t* row, uint16_t w) {
            if (hideUi_ || rowY < bandY) renderer.drawImage(row, 0, rowY, w, 1);
          },
          &gerr, 1);
      renderer.copyGrayscaleLsbBuffers();

      renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
      renderer.clearScreen(0x00);
      pack_->decodeAssetRows(
          static_cast<size_t>(loadedAsset_),
          [&](int rowY, const uint8_t* row, uint16_t w) {
            if (hideUi_ || rowY < bandY) renderer.drawImage(row, 0, rowY, w, 1);
          },
          &gerr, 2);
      renderer.copyGrayscaleMsbBuffers();
    }

    renderer.displayGrayBuffer();
    renderer.setRenderMode(GfxRenderer::BW);

    // Restore Plane 0 + dialogue UI into the BW framebuffer so subsequent
    // FAST_REFRESH dialogue steps or modal overlays preserve crisp art.
    renderer.clearScreen(0xFF);
    if (haveP0) {
      pack_->decodePackBitsRows(p0Cache.data(), p0Cache.size(), curAsset.w, curAsset.h, drawStoryRow, &gerr);
    } else {
      pack_->decodeAssetRows(static_cast<size_t>(loadedAsset_), drawStoryRow, &gerr, 0);
    }
    if (!hideUi_) {
      drawStoryBand();
      if (statusBar_) {
        renderer.fillRect(0, 0, W, 26, false);
        renderer.fillRect(0, 26, W, 1, true);
        GUI.drawDisplayStatusBar(renderer, UITheme::getHeaderRect(renderer, 0).y);
      }
    }
    textRefreshes_ = 0;
    renderer.cleanupGrayscaleWithFrameBuffer();
  } else {
    if (artChanged) {
      textRefreshes_ = 0;
    } else {
      ++textRefreshes_;
    }
    const bool fullStep = artChanged || (textRefreshes_ >= 8);
    if (fullStep) textRefreshes_ = 0;
    renderer.displayBuffer(fullStep ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  }

  paintedAsset_ = loadedAsset_;
}
