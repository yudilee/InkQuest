#include "RssReaderActivity.h"

#include <HalDisplay.h>
#include <HalStorage.h>
#include <Logging.h>
#include <MappedInputManager.h>

#ifndef SIMULATOR
#include <WiFi.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <unordered_set>

#include "CrossPointSettings.h"
#include "SilentRestart.h"
#include "activities/ActivityManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"
#include "util/HtmlArticleExtractor.h"
#include "util/HtmlToPlainText.h"
#include "util/QrUtils.h"

namespace {
constexpr char kTempXmlPath[] = "/.crosspoint/rss/tmp_feed.xml";
constexpr char kTempArtPath[] = "/.crosspoint/rss/tmp_art.html";
constexpr size_t kMaxBodyBytes = 4096;
constexpr size_t kMaxArticleHtmlBytes = 320 * 1024;
constexpr size_t kMaxArticleResponseBytes = 4 * 1024 * 1024;

struct StoredArticle {
  uint64_t idHash = 0;
  uint64_t syncedSec = 0;
  std::string title;
  std::string date;
  std::string link;
  std::string body;
};

std::string toLowerAscii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string extractHrefAttr(const std::string& rawTag) {
  const std::string low = toLowerAscii(rawTag);
  size_t p = low.find("href=");
  if (p == std::string::npos) return "";
  p += 5;
  if (p >= rawTag.size()) return "";
  const char q = rawTag[p];
  if (q == '"' || q == '\'') {
    const size_t e = rawTag.find(q, p + 1);
    if (e != std::string::npos) return rss::trimCopy(rawTag.substr(p + 1, e - (p + 1)));
  }
  return "";
}

std::string fitTextWidth(GfxRenderer& r, int fontId, const std::string& text, int maxW,
                         EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  if (r.getTextWidth(fontId, text.c_str(), style) <= maxW) return text;
  std::string out = text;
  while (out.size() > 3 && r.getTextWidth(fontId, (out + "...").c_str(), style) > maxW) {
    out.pop_back();
  }
  return out + "...";
}

void wrapTwoLines(GfxRenderer& r, int fontId, const std::string& text, int maxW, EpdFontFamily::Style style,
                  std::string& outLine1, std::string& outLine2) {
  outLine1.clear();
  outLine2.clear();
  size_t i = 0;
  while (i < text.size()) {
    while (i < text.size() && text[i] == ' ') ++i;
    if (i >= text.size()) break;
    size_t sp = text.find(' ', i);
    if (sp == std::string::npos) sp = text.size();
    std::string word = text.substr(i, sp - i);
    std::string cand = outLine1.empty() ? word : (outLine1 + " " + word);
    if (!outLine1.empty() && r.getTextWidth(fontId, cand.c_str(), style) > maxW) break;
    outLine1 = std::move(cand);
    i = sp + 1;
    if (r.getTextWidth(fontId, outLine1.c_str(), style) > maxW) break;
  }
  if (i < text.size()) {
    outLine2 = fitTextWidth(r, fontId, rss::trimCopy(text.substr(i)), maxW, style);
  }
}

const char* transportErrorLabel(HttpDownloader::DownloadError error) {
  switch (error) {
    case HttpDownloader::OK: return "OK";
    case HttpDownloader::HTTP_ERROR: return "HTTP/TLS error";
    case HttpDownloader::FILE_ERROR: return "SD write error";
    case HttpDownloader::ABORTED: return "Cancelled";
    case HttpDownloader::INSUFFICIENT_SPACE: return "No free space";
    case HttpDownloader::UNAUTHORIZED: return "HTTP 401/403";
    case HttpDownloader::FILE_EXISTS: return "File exists";
  }
  return "Download error";
}

HttpDownloader::DownloadError downloadRssUrl(const std::string& url, const std::string& destPath,
                                             const size_t maxBytes, const uint8_t maxAttempts) {
  HttpDownloader::DownloadOptions opts;
  // RSS uses the ESP-IDF TLS transport deliberately. wolfSSL's handshake and
  // response-header bookkeeping can exhaust the C3 heap after Wi-Fi is up;
  // mbedTLS reports allocation failures through esp_http_client instead of
  // letting std::vector/operator new abort the firmware.
  opts.transport = HttpDownloader::Transport::ESP_HTTP;
  opts.maxBytes = maxBytes;
  opts.maxAttempts = maxAttempts;
  return HttpDownloader::downloadToFile(url, destPath, nullptr, nullptr, "", "", opts);
}

std::string formatAgeAgo(uint64_t syncSec) {
  if (syncSec == 0) return "";
  const time_t now = std::time(nullptr);
  if (now <= 1700000000 || static_cast<uint64_t>(now) < syncSec) return "Synced";
  const uint64_t diff = static_cast<uint64_t>(now) - syncSec;
  char buf[24];
  if (diff < 120) return "Just now";
  if (diff < 3600) std::snprintf(buf, sizeof(buf), "%um ago", static_cast<unsigned>(diff / 60));
  else if (diff < 86400) std::snprintf(buf, sizeof(buf), "%uh ago", static_cast<unsigned>(diff / 3600));
  else std::snprintf(buf, sizeof(buf), "%ud ago", static_cast<unsigned>(diff / 86400));
  return buf;
}

std::string fetchFullArticleText(const std::string& url) {
  if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) return "";
  Storage.remove(kTempArtPath);
  HalFile out;
  if (!Storage.openFileForWrite("RSS", kTempArtPath, out)) return "";
  size_t written = 0;
  bool capped = false;
  bool writeFailed = false;
  HttpDownloader::DownloadOptions opts;
  opts.transport = HttpDownloader::Transport::ESP_HTTP;
  opts.userAgent = "CrossInkReader/2.0";
  // The response total may be much larger than the span that carries the
  // article, so accept the declared length and cap the bytes we copy.
  opts.maxBytes = kMaxArticleResponseBytes;
  opts.shouldCancel = [&]() { return written >= kMaxArticleHtmlBytes; };
  const auto result = HttpDownloader::streamUrl(
      url,
      [&](const uint8_t* data, const size_t len) {
        const size_t take = std::min(len, kMaxArticleHtmlBytes - written);
        if (take > 0 && out.write(data, take) != take) {
          writeFailed = true;
          return false;
        }
        written += take;
        if (written >= kMaxArticleHtmlBytes) capped = true;
        return true;
      },
      nullptr, "", "", opts);
  out.close();
  const bool cappedOk = capped && !writeFailed;
  const bool accepted = result == HttpDownloader::OK ||
                        ((result == HttpDownloader::ABORTED || result == HttpDownloader::FILE_ERROR) && cappedOk);
  if (!accepted || writeFailed || written == 0) {
    Storage.remove(kTempArtPath);
    return "";
  }
  HalFile f;
  if (!Storage.openFileForRead("RSS", kTempArtPath, f)) {
    Storage.remove(kTempArtPath);
    return "";
  }
  HtmlArticleExtractor extractor(rss::kMaxFullArticleBytes);
  char buf[1024];
  int n = 0;
  while (!extractor.done() && (n = f.read(buf, sizeof(buf))) > 0) {
    extractor.feed(buf, static_cast<size_t>(n));
  }
  f.close();
  Storage.remove(kTempArtPath);
  const bool usedRegion = extractor.usedRegion();
  std::string txt = extractor.finish();
  // A fallback that only found a caption/legal notice is not full text.
  if (txt.size() < (usedRegion ? 400u : 700u)) return "";
  return txt;
}

std::vector<StoredArticle> loadStoredArticles(int feedIdx) {
  std::vector<StoredArticle> out;
  HalFile f;
  if (!Storage.openFileForRead("RSS", rss::datPathForIndex(feedIdx).c_str(), f)) return out;
  char magic[4];
  uint16_t count = 0;
  if (f.read(magic, 4) != 4 || std::memcmp(magic, rss::kDatMagic2, 4) != 0 || f.read(&count, 2) != 2) {
    f.close();
    return out;
  }
  uint64_t syncSec = 0;
  std::string err;
  rss::loadFeedMeta(feedIdx, syncSec, err);

  for (uint16_t i = 0; i < count && i < rss::kMaxArticlesPerFeed; ++i) {
    uint8_t flags = 0;
    uint16_t tLen = 0, dLen = 0, lLen = 0, bLen = 0;
    if (f.read(&flags, 1) != 1) break;
    if (f.read(&tLen, 2) != 2) break;
    std::string title(tLen, '\0');
    if (tLen > 0 && f.read(&title[0], tLen) != tLen) break;
    if (f.read(&dLen, 2) != 2) break;
    std::string date(dLen, '\0');
    if (dLen > 0 && f.read(&date[0], dLen) != dLen) break;
    if (f.read(&lLen, 2) != 2) break;
    std::string link(lLen, '\0');
    if (lLen > 0 && f.read(&link[0], lLen) != lLen) break;
    if (f.read(&bLen, 2) != 2) break;
    std::string body(bLen, '\0');
    if (bLen > 0 && f.read(&body[0], bLen) != bLen) break;

    StoredArticle a;
    a.idHash = rss::fnv1a64(link.empty() ? title : link);
    a.syncedSec = syncSec;
    a.title = std::move(title);
    a.date = std::move(date);
    a.link = std::move(link);
    a.body = std::move(body);
    out.push_back(std::move(a));
  }
  f.close();
  return out;
}

struct StoredArticleRef {
  uint64_t idHash = 0;
  uint16_t bodyLen = 0;
  std::string link;
};

std::vector<StoredArticleRef> loadStoredArticleRefs(int feedIdx) {
  std::vector<StoredArticleRef> out;
  HalFile f;
  if (!Storage.openFileForRead("RSS", rss::datPathForIndex(feedIdx).c_str(), f)) return out;
  char magic[4];
  uint16_t count = 0;
  if (f.read(magic, 4) != 4 || std::memcmp(magic, rss::kDatMagic2, 4) != 0 || f.read(&count, 2) != 2) {
    f.close();
    return out;
  }
  for (uint16_t i = 0; i < count && i < rss::kMaxArticlesPerFeed; ++i) {
    uint8_t flags = 0;
    uint16_t tLen = 0, dLen = 0, lLen = 0, bLen = 0;
    if (f.read(&flags, 1) != 1) break;
    if (f.read(&tLen, 2) != 2) break;
    std::string title(tLen, '\0');
    if (tLen > 0 && f.read(&title[0], tLen) != tLen) break;
    if (f.read(&dLen, 2) != 2) break;
    if (dLen > 0) f.seek(f.position() + dLen);
    if (f.read(&lLen, 2) != 2) break;
    std::string link(lLen, '\0');
    if (lLen > 0 && f.read(&link[0], lLen) != lLen) break;
    if (f.read(&bLen, 2) != 2) break;
    const uint32_t bOff = static_cast<uint32_t>(f.position());
    f.seek(bOff + bLen);
    StoredArticleRef r;
    r.idHash = rss::fnv1a64(link.empty() ? title : link);
    r.bodyLen = bLen;
    r.link = std::move(link);
    out.push_back(std::move(r));
  }
  f.close();
  return out;
}

void pruneFullArticleSidecars(int feedIdx, const std::vector<StoredArticleRef>& refs) {
  char prefix[32];
  std::snprintf(prefix, sizeof(prefix), "full_%d_", feedIdx);
  std::unordered_set<std::string> keep;
  for (const auto& r : refs) {
    char name[80];
    std::snprintf(name, sizeof(name), "full_%d_%016llx.txt", feedIdx, static_cast<unsigned long long>(r.idHash));
    keep.insert(name);
  }
  HalFile dir = Storage.open(rss::kRssDir);
  if (!dir || !dir.isDirectory()) return;
  dir.rewindDirectory();
  std::vector<std::string> remove;
  char name[128];
  for (HalFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    entry.getName(name, sizeof(name));
    if (std::strncmp(name, prefix, std::strlen(prefix)) == 0 && keep.find(name) == keep.end()) {
      remove.emplace_back(name);
    }
    entry.close();
  }
  dir.close();
  for (const auto& stale : remove) {
    const std::string path = std::string(rss::kRssDir) + "/" + stale;
    Storage.remove(path.c_str());
  }
}
}  // namespace

RssReaderActivity::RssReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool autoSync)
    : Activity("RssReader", renderer, mappedInput), autoSync_(autoSync) {}

int RssReaderActivity::readerFontId() const {
  switch (fontStep_) {
    case 0: return UI_10_FONT_ID;
    case 1: return SETTINGS.getReaderFontId();
    case 2: return BITTER_14_FONT_ID;
    case 3: return BITTER_16_FONT_ID;
    default: return UI_12_FONT_ID;
  }
}

void RssReaderActivity::onEnter() {
  Activity::onEnter();
  loadFeeds();
  fullRefreshNext_ = true;
  if (autoSync_) {
    autoSync_ = false;
    startSync();
  } else {
    requestUpdate(true);
  }
}

void RssReaderActivity::onExit() {
#ifndef SIMULATOR
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
#endif
  Activity::onExit();
}

void RssReaderActivity::loadFeeds() {
  rss::loadFeedsConfig(feeds_);
  const int totalRows = 2 + static_cast<int>(feeds_.size());
  if (feedRow_ >= totalRows) feedRow_ = 0;
}

void RssReaderActivity::loadFeedArticles(int feedIdx) {
  articles_.clear();
  articleIdx_ = 0;
  allUnreadMode_ = false;
  if (feedIdx < 0 || feedIdx >= static_cast<int>(feeds_.size())) return;

  HalFile f;
  if (!Storage.openFileForRead("RSS", rss::datPathForIndex(feedIdx).c_str(), f)) return;
  char magic[4];
  uint16_t count = 0;
  if (f.read(magic, 4) != 4 || std::memcmp(magic, rss::kDatMagic2, 4) != 0 || f.read(&count, 2) != 2) {
    f.close();
    return;
  }
  const uint64_t readMask = rss::loadMask64(rss::readMaskPathForIndex(feedIdx));
  const uint64_t starMask = rss::loadMask64(rss::starMaskPathForIndex(feedIdx));
  for (uint16_t i = 0; i < count && i < rss::kMaxArticlesPerFeed; ++i) {
    uint8_t flags = 0;
    uint16_t tLen = 0, dLen = 0, lLen = 0, bLen = 0;
    if (f.read(&flags, 1) != 1) break;
    if (f.read(&tLen, 2) != 2) break;
    std::string title(tLen, '\0');
    if (tLen > 0 && f.read(&title[0], tLen) != tLen) break;
    if (f.read(&dLen, 2) != 2) break;
    std::string date(dLen, '\0');
    if (dLen > 0 && f.read(&date[0], dLen) != dLen) break;
    if (f.read(&lLen, 2) != 2) break;
    std::string link(lLen, '\0');
    if (lLen > 0 && f.read(&link[0], lLen) != lLen) break;
    if (f.read(&bLen, 2) != 2) break;
    const uint32_t bOff = static_cast<uint32_t>(f.position());
    f.seek(bOff + bLen);

    ArticleMeta m;
    m.feedIdx = feedIdx;
    m.localIdx = i;
    m.idHash = rss::fnv1a64(link.empty() ? title : link);
    m.sourceName = feeds_[feedIdx].name;
    m.title = std::move(title);
    m.date = std::move(date);
    m.link = std::move(link);
    m.bodyOffset = bOff;
    m.bodyLen = bLen;
    m.isRead = ((readMask & (1ULL << i)) != 0);
    m.isStarred = ((starMask & (1ULL << i)) != 0);
    articles_.push_back(std::move(m));
  }
  f.close();
}

void RssReaderActivity::loadAllUnreadArticles() {
  articles_.clear();
  articleIdx_ = 0;
  allUnreadMode_ = true;
  for (int fi = 0; fi < static_cast<int>(feeds_.size()); ++fi) {
    HalFile f;
    if (!Storage.openFileForRead("RSS", rss::datPathForIndex(fi).c_str(), f)) continue;
    char magic[4];
    uint16_t count = 0;
    if (f.read(magic, 4) != 4 || std::memcmp(magic, rss::kDatMagic2, 4) != 0 || f.read(&count, 2) != 2) {
      f.close();
      continue;
    }
    const uint64_t readMask = rss::loadMask64(rss::readMaskPathForIndex(fi));
    const uint64_t starMask = rss::loadMask64(rss::starMaskPathForIndex(fi));
    for (uint16_t i = 0; i < count && i < rss::kMaxArticlesPerFeed; ++i) {
      uint8_t flags = 0;
      uint16_t tLen = 0, dLen = 0, lLen = 0, bLen = 0;
      if (f.read(&flags, 1) != 1) break;
      if (f.read(&tLen, 2) != 2) break;
      std::string title(tLen, '\0');
      if (tLen > 0 && f.read(&title[0], tLen) != tLen) break;
      if (f.read(&dLen, 2) != 2) break;
      std::string date(dLen, '\0');
      if (dLen > 0 && f.read(&date[0], dLen) != dLen) break;
      if (f.read(&lLen, 2) != 2) break;
      std::string link(lLen, '\0');
      if (lLen > 0 && f.read(&link[0], lLen) != lLen) break;
      if (f.read(&bLen, 2) != 2) break;
      const uint32_t bOff = static_cast<uint32_t>(f.position());
      f.seek(bOff + bLen);

      if ((readMask & (1ULL << i)) != 0) continue;  // unread only
      ArticleMeta m;
      m.feedIdx = fi;
      m.localIdx = i;
      m.idHash = rss::fnv1a64(link.empty() ? title : link);
      m.sourceName = feeds_[fi].name;
      m.title = std::move(title);
      m.date = std::move(date);
      m.link = std::move(link);
      m.bodyOffset = bOff;
      m.bodyLen = bLen;
      m.isRead = false;
      m.isStarred = ((starMask & (1ULL << i)) != 0);
      articles_.push_back(std::move(m));
      if (articles_.size() >= 60) break;
    }
    f.close();
    if (articles_.size() >= 60) break;
  }
}

void RssReaderActivity::setArticleRead(int idx, bool read) {
  if (idx < 0 || idx >= static_cast<int>(articles_.size()) || articles_[idx].isRead == read) return;
  auto& a = articles_[idx];
  a.isRead = read;
  if (a.feedIdx >= 0 && a.feedIdx < static_cast<int>(feeds_.size())) {
    if (read && feeds_[a.feedIdx].unreadCount > 0) --feeds_[a.feedIdx].unreadCount;
    else if (!read) ++feeds_[a.feedIdx].unreadCount;
    uint64_t mask = rss::loadMask64(rss::readMaskPathForIndex(a.feedIdx));
    if (read) mask |= (1ULL << a.localIdx);
    else mask &= ~(1ULL << a.localIdx);
    rss::saveMask64(rss::readMaskPathForIndex(a.feedIdx), mask);
  }
}

void RssReaderActivity::toggleArticleStar(int idx) {
  if (idx < 0 || idx >= static_cast<int>(articles_.size())) return;
  auto& a = articles_[idx];
  a.isStarred = !a.isStarred;
  uint64_t mask = rss::loadMask64(rss::starMaskPathForIndex(a.feedIdx));
  if (a.isStarred) mask |= (1ULL << a.localIdx);
  else mask &= ~(1ULL << a.localIdx);
  rss::saveMask64(rss::starMaskPathForIndex(a.feedIdx), mask);
}

void RssReaderActivity::openArticle(int idx) {
  if (idx < 0 || idx >= static_cast<int>(articles_.size())) return;
  articleIdx_ = idx;
  showQr_ = false;
  setArticleRead(idx, true);

  currentBody_.clear();
  const auto& art = articles_[idx];
  std::string fullText;
  const bool usedFullText = art.feedIdx >= 0 && art.feedIdx < static_cast<int>(feeds_.size()) &&
                            rss::loadFullArticleText(art.feedIdx, art.idHash, fullText);
  if (usedFullText) {
    currentBody_ = std::move(fullText);
  } else if (art.bodyLen > 0) {
    HalFile f;
    if (Storage.openFileForRead("RSS", rss::datPathForIndex(art.feedIdx).c_str(), f)) {
      f.seek(art.bodyOffset);
      currentBody_.resize(art.bodyLen);
      const int rd = f.read(&currentBody_[0], art.bodyLen);
      if (rd >= 0) currentBody_.resize(static_cast<size_t>(rd));
      f.close();
    }
  }
  if (currentBody_.empty()) currentBody_ = "(No article text in feed.)";
  LOG_DBG("RSS", "Opened article %d: %u bytes%s", idx, static_cast<unsigned>(currentBody_.size()),
          usedFullText ? " (full text)" : "");
  paginateCurrentArticle();

  auto it = savedPages_.find(art.idHash);
  const int totalPages = std::max(1, (static_cast<int>(wrappedLines_.size()) + linesPerPage_ - 1) / linesPerPage_);
  pageIdx_ = (it != savedPages_.end() && it->second < totalPages) ? it->second : 0;
  pageTurns_ = 0;
  view_ = View::READER;
  fullRefreshNext_ = true;
  requestUpdate();
}

void RssReaderActivity::paginateCurrentArticle() {
  wrappedLines_.clear();
  const int fontId = readerFontId();
  const int maxW = renderer.getScreenWidth() - 40;
  const int bodyH = renderer.getScreenHeight() - 196;
  const int lineH = renderer.getLineHeight(fontId) + 4;
  linesPerPage_ = std::max(6, bodyH / std::max(14, lineH));

  std::string fullText;
  if (articleIdx_ >= 0 && articleIdx_ < static_cast<int>(articles_.size())) {
    const auto& a = articles_[articleIdx_];
    fullText = a.title + "\n";
    if (!a.sourceName.empty() || !a.date.empty()) {
      fullText += a.sourceName;
      if (!a.sourceName.empty() && !a.date.empty()) fullText += " · ";
      fullText += a.date + "\n";
    }
    fullText += "---\n";
  }
  fullText += currentBody_;

  std::string para;
  auto flushPara = [&]() {
    if (para.empty()) {
      wrappedLines_.emplace_back("");
      return;
    }
    size_t i = 0;
    while (i < para.size()) {
      while (i < para.size() && para[i] == ' ') ++i;
      if (i >= para.size()) break;
      std::string line;
      while (i < para.size()) {
        size_t sp = para.find(' ', i);
        if (sp == std::string::npos) sp = para.size();
        std::string word = para.substr(i, sp - i);
        std::string cand = line.empty() ? word : (line + " " + word);
        if (!line.empty() && renderer.getTextWidth(fontId, cand.c_str()) > maxW) break;
        line = std::move(cand);
        i = sp + 1;
        if (renderer.getTextWidth(fontId, line.c_str()) > maxW) break;
      }
      if (!line.empty()) wrappedLines_.push_back(std::move(line));
    }
  };

  for (char c : fullText) {
    if (c == '\r') continue;
    if (c == '\n') {
      flushPara();
      para.clear();
    } else {
      para.push_back(c);
    }
  }
  if (!para.empty()) flushPara();
  if (wrappedLines_.empty()) wrappedLines_.emplace_back("(Empty)");
}

void RssReaderActivity::startSync() {
  if (feeds_.empty()) {
    statusMsg_ = "No feeds in /rss/feeds.txt";
    requestUpdate();
    return;
  }
#ifndef SIMULATOR
  if (WiFi.status() != WL_CONNECTED) {
    if (ESP.getFreeHeap() < 65000) {
      silentRestartToNetwork(NetworkBootTarget::RSS);
      return;
    }
    syncing_ = true;
    syncDone_ = 0;
    syncTotal_ = static_cast<int>(feeds_.size());
    syncFeedName_ = "Connecting Wi-Fi...";
    requestUpdate();
    startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput, true),
                           [this](const ActivityResult& result) { onWifiComplete(!result.isCancelled); });
    return;
  }
#endif
  syncing_ = true;
  syncPending_ = true;
  syncDone_ = 0;
  syncTotal_ = static_cast<int>(feeds_.size());
  syncFeedName_ = "Starting sync...";
  requestUpdate();
}

void RssReaderActivity::onWifiComplete(bool connected) {
  if (!connected) {
    syncing_ = false;
    statusMsg_ = "Wi-Fi cancelled/failed";
#ifndef SIMULATOR
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
#endif
    fullRefreshNext_ = true;
    requestUpdate();
    return;
  }
  syncPending_ = true;
  syncDone_ = 0;
  syncTotal_ = static_cast<int>(feeds_.size());
  syncFeedName_ = "Starting sync...";
  requestUpdate();
}

void RssReaderActivity::syncAllFeeds() {
  syncing_ = true;
  syncDone_ = 0;
  syncTotal_ = static_cast<int>(feeds_.size());
  int okFeeds = 0;
  uint16_t totalNew = 0;
  const time_t nowT = std::time(nullptr);
  const uint64_t nowSec = (nowT > 1700000000) ? static_cast<uint64_t>(nowT) : 0;
#ifndef SIMULATOR
  LOG_INF("RSS", "Sync start: feeds=%d free=%u maxAlloc=%u", static_cast<int>(feeds_.size()), ESP.getFreeHeap(),
          ESP.getMaxAllocHeap());
#endif

  for (int i = 0; i < static_cast<int>(feeds_.size()); ++i) {
    syncDone_ = i;
    syncFeedName_ = feeds_[i].name;
    requestUpdateAndWait();
#ifndef SIMULATOR
    LOG_INF("RSS", "Sync feed %d/%d free=%u maxAlloc=%u", i + 1, static_cast<int>(feeds_.size()),
            ESP.getFreeHeap(), ESP.getMaxAllocHeap());
#endif

    Storage.remove(kTempXmlPath);
    const auto err = downloadRssUrl(feeds_[i].url, kTempXmlPath, 2 * 1024 * 1024, 2);
    if (err == HttpDownloader::OK) {
      uint16_t cnt = 0, unread = 0, newItems = 0;
      std::string mergeErr;
      if (parseAndMergeFeed(i, kTempXmlPath, cnt, unread, newItems, &mergeErr)) {
        feeds_[i].cachedCount = cnt;
        feeds_[i].unreadCount = unread;
        feeds_[i].lastSyncSec = nowSec;
        feeds_[i].lastError = "OK";
        rss::saveFeedMeta(i, nowSec, "OK");
        totalNew += newItems;
        ++okFeeds;
        prefetchFullArticles(i);
      } else {
        feeds_[i].lastError = mergeErr.empty() ? "Parse error" : mergeErr;
        rss::saveFeedMeta(i, feeds_[i].lastSyncSec, feeds_[i].lastError);
      }
    } else {
      feeds_[i].lastError = transportErrorLabel(err);
      rss::saveFeedMeta(i, feeds_[i].lastSyncSec, feeds_[i].lastError);
      LOG_ERR("RSS", "Download failed (%d: %s) for %s", static_cast<int>(err), feeds_[i].lastError.c_str(),
              feeds_[i].url.c_str());
    }
    Storage.remove(kTempXmlPath);
  }

#ifndef SIMULATOR
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
#endif
  syncing_ = false;
  char doneMsg[64];
  std::snprintf(doneMsg, sizeof(doneMsg), "Synced %d/%d (+%u new, Wi-Fi OFF)", okFeeds, syncTotal_,
                static_cast<unsigned>(totalNew));
  statusMsg_ = doneMsg;
  fullRefreshNext_ = true;
  requestUpdate();
}

void RssReaderActivity::prefetchFullArticles(int feedIdx) {
  if (feedIdx < 0 || feedIdx >= static_cast<int>(feeds_.size())) return;
  const auto& cfg = feeds_[feedIdx];
  const auto refs = loadStoredArticleRefs(feedIdx);
  const uint64_t readMask = rss::loadMask64(rss::readMaskPathForIndex(feedIdx));
  if (cfg.fetchFull) {
    int unreadSlots = 0;
    int fetched = 0;
    int saved = 0;
    bool showedProgress = false;
    for (size_t i = 0; i < refs.size() && unreadSlots < 5; ++i) {
      if ((readMask & (1ULL << i)) != 0) continue;
      ++unreadSlots;
      const auto& ref = refs[i];
      if (ref.link.empty() || rss::hasFullArticleText(feedIdx, ref.idHash)) continue;
      if (!showedProgress) {
        syncFeedName_ = cfg.name + " (full text)";
        requestUpdateAndWait();
        showedProgress = true;
      }
      ++fetched;
      std::string full = fetchFullArticleText(ref.link);
      // Older caches truncated fetched pages at kMaxBodyBytes. Prefer the
      // cleaner extraction even when it is shorter than that legacy body.
      if (!full.empty() && (full.size() > ref.bodyLen || ref.bodyLen >= kMaxBodyBytes) &&
          rss::saveFullArticleText(feedIdx, ref.idHash, full)) {
        ++saved;
      }
    }
    if (fetched > 0) {
      LOG_INF("RSS", "Full text feed %d: fetched=%d saved=%d", feedIdx, fetched, saved);
    }
  }
  pruneFullArticleSidecars(feedIdx, refs);
}

bool RssReaderActivity::parseAndMergeFeed(int feedIdx, const std::string& xmlPath, uint16_t& outTotal,
                                          uint16_t& outUnread, uint16_t& outNew, std::string* errOut) const {
  outTotal = 0;
  outUnread = 0;
  outNew = 0;
  if (feedIdx < 0 || feedIdx >= static_cast<int>(feeds_.size())) {
    if (errOut) *errOut = "Bad feed index";
    return false;
  }
  const auto& cfg = feeds_[feedIdx];

  HalFile rf;
  if (!Storage.openFileForRead("RSS", xmlPath.c_str(), rf)) {
    if (errOut) *errOut = "Cannot read downloaded XML";
    return false;
  }

  std::vector<StoredArticle> fresh;
  fresh.reserve(cfg.maxItems);

  bool inItem = false, inTag = false, inCdata = false;
  std::string curTag, activeField, fieldBuf;
  StoredArticle cur;

  const time_t nowT = std::time(nullptr);
  const uint64_t nowSec = (nowT > 1700000000) ? static_cast<uint64_t>(nowT) : 0;

  auto finishField = [&]() {
    if (!inItem || activeField.empty()) {
      fieldBuf.clear();
      activeField.clear();
      return;
    }
    if (activeField == "title") {
      if (cur.title.empty()) cur.title = rss::trimCopy(htmlToPlainText(fieldBuf, '\0'));
    } else if (activeField == "link") {
      if (cur.link.empty()) cur.link = rss::trimCopy(fieldBuf);
    } else if (activeField == "pubdate" || activeField == "updated" || activeField == "published") {
      if (cur.date.empty()) {
        cur.date = rss::trimCopy(htmlToPlainText(fieldBuf, '\0'));
        if (cur.date.size() > 22) cur.date.resize(22);
      }
    } else if (activeField == "content:encoded" || activeField == "content" || activeField == "description" ||
               activeField == "summary") {
      std::string txt = rss::trimCopy(htmlToPlainText(fieldBuf, '\0'));
      if (txt.size() > cur.body.size()) {
        if (txt.size() > kMaxBodyBytes) txt.resize(kMaxBodyBytes);
        cur.body = std::move(txt);
      }
    }
    fieldBuf.clear();
    activeField.clear();
  };

  char chunk[1024];
  int rd = 0;
  while ((rd = rf.read(chunk, sizeof(chunk))) > 0 && fresh.size() < cfg.maxItems) {
    for (int i = 0; i < rd; ++i) {
      const char c = chunk[i];
      if (inCdata) {
        if (inItem && !activeField.empty() && fieldBuf.size() < 12288) {
          fieldBuf.push_back(c);
          const size_t n = fieldBuf.size();
          if (n >= 3 && fieldBuf[n - 3] == ']' && fieldBuf[n - 2] == ']' && fieldBuf[n - 1] == '>') {
            fieldBuf.resize(n - 3);
            inCdata = false;
          }
        } else {
          curTag.push_back(c);
          if (curTag.size() >= 3 && curTag.substr(curTag.size() - 3) == "]]>") {
            curTag.clear();
            inCdata = false;
          } else if (curTag.size() > 16) {
            curTag.erase(0, curTag.size() - 3);
          }
        }
        continue;
      }

      if (!inTag) {
        if (c == '<') {
          inTag = true;
          curTag.clear();
        } else if (inItem && !activeField.empty() && fieldBuf.size() < 12288) {
          fieldBuf.push_back(c);
        }
      } else {
        curTag.push_back(c);
        if (curTag == "![CDATA[") {
          inTag = false;
          inCdata = true;
          curTag.clear();
          continue;
        }
        if (c == '>') {
          inTag = false;
          curTag.pop_back();
          std::string tag = rss::trimCopy(curTag);
          const size_t sp = tag.find_first_of(" \t\r\n");
          if (sp != std::string::npos) tag.resize(sp);
          tag = toLowerAscii(tag);

          if (tag == "item" || tag == "entry") {
            inItem = true;
            cur = StoredArticle{};
            cur.syncedSec = nowSec;
            activeField.clear();
            fieldBuf.clear();
          } else if (tag == "/item" || tag == "/entry") {
            finishField();
            if (!cur.title.empty()) {
              cur.idHash = rss::fnv1a64(cur.link.empty() ? cur.title : cur.link);
              fresh.push_back(std::move(cur));
            }
            inItem = false;
          } else if (inItem) {
            if (!tag.empty() && tag[0] == '/') {
              if (tag.substr(1) == activeField) finishField();
            } else if (tag == "link") {
              const std::string href = extractHrefAttr(curTag);
              if (!href.empty() && cur.link.empty()) cur.link = href;
              if (curTag.empty() || curTag.back() != '/') {
                activeField = "link";
                fieldBuf.clear();
              }
            } else if (tag == "title" || tag == "pubdate" || tag == "updated" || tag == "published" ||
                       tag == "description" || tag == "summary" || tag == "content" || tag == "content:encoded") {
              activeField = tag;
              fieldBuf.clear();
            } else if (!activeField.empty() && fieldBuf.size() < 12288) {
              fieldBuf.push_back('<');
              fieldBuf.append(curTag);
              fieldBuf.push_back('>');
            }
          }
          curTag.clear();
        } else if (curTag.size() >= 256) {
          inTag = false;
          curTag.clear();
        }
      }
    }
  }
  rf.close();
  if (fresh.empty()) {
    // A 200 response that contains no RSS/Atom items is a failed sync. Keep the
    // previous cache instead of overwriting it with an empty one.
    if (errOut) *errOut = "No RSS/Atom items";
    return false;
  }

  // Preserve read & starred hashes from existing cache
  const auto existing = loadStoredArticles(feedIdx);
  const uint64_t oldReadMask = rss::loadMask64(rss::readMaskPathForIndex(feedIdx));
  const uint64_t oldStarMask = rss::loadMask64(rss::starMaskPathForIndex(feedIdx));
  std::unordered_set<uint64_t> readSet, starSet, seenSet;
  for (size_t i = 0; i < existing.size(); ++i) {
    if (oldReadMask & (1ULL << i)) readSet.insert(existing[i].idHash);
    if (oldStarMask & (1ULL << i)) starSet.insert(existing[i].idHash);
  }

  std::vector<StoredArticle> merged;
  merged.reserve(cfg.maxItems);
  for (auto& a : fresh) {
    if (seenSet.insert(a.idHash).second) {
      if (readSet.find(a.idHash) == readSet.end()) ++outNew;
      merged.push_back(std::move(a));
    }
  }
  const uint64_t maxAgeSec = static_cast<uint64_t>(cfg.keepDays) * 86400ULL;
  for (const auto& old : existing) {
    if (merged.size() >= cfg.maxItems) break;
    if (!seenSet.insert(old.idHash).second) continue;
    const bool starred = (starSet.find(old.idHash) != starSet.end());
    if (!starred && nowSec > 0 && old.syncedSec > 0 && (nowSec - old.syncedSec) > maxAgeSec) continue;
    merged.push_back(old);
  }

  HalFile wf;
  if (!Storage.openFileForWrite("RSS", rss::datPathForIndex(feedIdx).c_str(), wf)) {
    if (errOut) *errOut = "Cannot write article cache";
    return false;
  }
  wf.write(rss::kDatMagic2, 4);
  const uint16_t count = static_cast<uint16_t>(merged.size());
  wf.write(&count, 2);

  uint64_t newReadMask = 0;
  uint64_t newStarMask = 0;
  for (uint16_t i = 0; i < count; ++i) {
    const auto& a = merged[i];
    if (readSet.find(a.idHash) != readSet.end()) newReadMask |= (1ULL << i);
    else ++outUnread;
    if (starSet.find(a.idHash) != starSet.end()) newStarMask |= (1ULL << i);

    const uint8_t flags = 0;
    const uint16_t tLen = static_cast<uint16_t>(std::min<size_t>(a.title.size(), 256));
    const uint16_t dLen = static_cast<uint16_t>(std::min<size_t>(a.date.size(), 64));
    const uint16_t lLen = static_cast<uint16_t>(std::min<size_t>(a.link.size(), 256));
    const uint16_t bLen = static_cast<uint16_t>(std::min<size_t>(a.body.size(), kMaxBodyBytes));
    wf.write(&flags, 1);
    wf.write(&tLen, 2);
    if (tLen > 0) wf.write(a.title.data(), tLen);
    wf.write(&dLen, 2);
    if (dLen > 0) wf.write(a.date.data(), dLen);
    wf.write(&lLen, 2);
    if (lLen > 0) wf.write(a.link.data(), lLen);
    wf.write(&bLen, 2);
    if (bLen > 0) wf.write(a.body.data(), bLen);
  }
  wf.close();
  rss::saveMask64(rss::readMaskPathForIndex(feedIdx), newReadMask);
  rss::saveMask64(rss::starMaskPathForIndex(feedIdx), newStarMask);
  outTotal = count;
  return true;
}

void RssReaderActivity::loop() {
  if (syncPending_) {
    syncPending_ = false;
    syncAllFeeds();
    return;
  }
  if (syncing_) return;
  using B = MappedInputManager::Button;

  if (mappedInput.wasReleased(B::Back)) {
    if (showQr_) {
      showQr_ = false;
      fullRefreshNext_ = true;
      requestUpdate();
    } else if (view_ == View::READER) {
      view_ = View::ARTICLES;
      fullRefreshNext_ = true;
      requestUpdate();
    } else if (view_ == View::ARTICLES) {
      view_ = View::FEEDS;
      fullRefreshNext_ = true;
      requestUpdate();
    } else {
      finish();
    }
    return;
  }

  if (view_ == View::FEEDS) {
    const int totalRows = 2 + static_cast<int>(feeds_.size());
    if (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack)) {
      feedRow_ = (feedRow_ + totalRows - 1) % totalRows;
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageForward)) {
      feedRow_ = (feedRow_ + 1) % totalRows;
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Right)) {
      startSync();
    } else if (mappedInput.isPressed(B::Confirm) && mappedInput.getHeldTime() >= 600 && !confirmHoldHandled_ &&
               feedRow_ >= 2) {
      confirmHoldHandled_ = true;
      // Mark entire feed as read
      const int fi = feedRow_ - 2;
      rss::saveMask64(rss::readMaskPathForIndex(fi), ~0ULL);
      feeds_[fi].unreadCount = 0;
      statusMsg_ = "Marked all read: " + feeds_[fi].name;
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Confirm)) {
      if (confirmHoldHandled_) {
        confirmHoldHandled_ = false;
        return;
      }
      if (feedRow_ == 0) {
        startSync();
      } else if (feedRow_ == 1) {
        loadAllUnreadArticles();
        view_ = View::ARTICLES;
        fullRefreshNext_ = true;
        requestUpdate();
      } else {
        loadFeedArticles(feedRow_ - 2);
        view_ = View::ARTICLES;
        fullRefreshNext_ = true;
        requestUpdate();
      }
    }
    return;
  }

  if (view_ == View::ARTICLES) {
    if (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack)) {
      if (!articles_.empty())
        articleIdx_ = (articleIdx_ + static_cast<int>(articles_.size()) - 1) % static_cast<int>(articles_.size());
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageForward)) {
      if (!articles_.empty()) articleIdx_ = (articleIdx_ + 1) % static_cast<int>(articles_.size());
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Right)) {
      toggleArticleStar(articleIdx_);
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Left)) {
      if (!articles_.empty()) {
        setArticleRead(articleIdx_, !articles_[articleIdx_].isRead);
        requestUpdate();
      }
    } else if (mappedInput.wasReleased(B::Confirm)) {
      openArticle(articleIdx_);
    }
    return;
  }

  // View::READER
  if (showQr_) {
    if (mappedInput.wasReleased(B::Confirm)) {
      showQr_ = false;
      fullRefreshNext_ = true;
      requestUpdate();
    }
    return;
  }

  const int totalPages = std::max(1, (static_cast<int>(wrappedLines_.size()) + linesPerPage_ - 1) / linesPerPage_);
  if (mappedInput.wasReleased(B::PageBack) || mappedInput.wasReleased(B::Up)) {
    if (pageIdx_ > 0) {
      --pageIdx_;
      savedPages_[articles_[articleIdx_].idHash] = pageIdx_;
      if ((++pageTurns_ % 5) == 0) fullRefreshNext_ = true;
      requestUpdate();
    }
  } else if (mappedInput.wasReleased(B::PageForward) || mappedInput.wasReleased(B::Down)) {
    if (pageIdx_ + 1 < totalPages) {
      ++pageIdx_;
      savedPages_[articles_[articleIdx_].idHash] = pageIdx_;
      if ((++pageTurns_ % 5) == 0) fullRefreshNext_ = true;
      requestUpdate();
    }
  } else if (mappedInput.isPressed(B::Confirm) && mappedInput.getHeldTime() >= 600 && !confirmHoldHandled_) {
    confirmHoldHandled_ = true;
    if (!articles_[articleIdx_].link.empty()) {
      showQr_ = true;
      fullRefreshNext_ = true;
      requestUpdate();
    }
  } else if (mappedInput.wasReleased(B::Confirm)) {
    if (confirmHoldHandled_) {
      confirmHoldHandled_ = false;
      return;
    }
    fontStep_ = (fontStep_ + 1) % 4;
    paginateCurrentArticle();
    const int newPages = std::max(1, (static_cast<int>(wrappedLines_.size()) + linesPerPage_ - 1) / linesPerPage_);
    if (pageIdx_ >= newPages) pageIdx_ = newPages - 1;
    savedPages_[articles_[articleIdx_].idHash] = pageIdx_;
    fullRefreshNext_ = true;
    requestUpdate();
  } else if (mappedInput.wasReleased(B::Left)) {
    if (articleIdx_ > 0) openArticle(articleIdx_ - 1);
  } else if (mappedInput.wasReleased(B::Right)) {
    if (articleIdx_ + 1 < static_cast<int>(articles_.size())) openArticle(articleIdx_ + 1);
  }
}

void RssReaderActivity::render(RenderLock&&) {
  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  renderer.clearScreen(0xFF);

  if (syncing_) {
    renderer.drawText(UI_12_FONT_ID, 20, 22, "RSS Sync (Wi-Fi)", true, EpdFontFamily::BOLD);
    renderer.drawLine(16, 54, W - 16, 54, 2, true);
    renderer.drawRect(24, H / 2 - 70, W - 48, 130, 2, true);
    char hdr[48];
    std::snprintf(hdr, sizeof(hdr), "Feed %d of %d", std::min(syncDone_ + 1, std::max(1, syncTotal_)),
                  std::max(1, syncTotal_));
    renderer.drawCenteredText(UI_12_FONT_ID, H / 2 - 46, hdr, true, EpdFontFamily::BOLD);
    renderer.drawCenteredText(UI_10_FONT_ID, H / 2 - 12,
                              fitTextWidth(renderer, UI_10_FONT_ID, syncFeedName_, W - 80).c_str(), true);
    const int barW = W - 96;
    renderer.drawRect(48, H / 2 + 22, barW, 16, 1, true);
    if (syncTotal_ > 0) {
      const int fillW = (barW * syncDone_) / syncTotal_;
      if (fillW > 2) renderer.fillRect(50, H / 2 + 24, fillW - 4, 12, true);
    }
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
    return;
  }

  renderer.drawText(UI_12_FONT_ID, 20, 22, "RSS Reader", true, EpdFontFamily::BOLD);
  uint32_t totalUnread = 0;
  uint64_t latestSync = 0;
  for (const auto& f : feeds_) {
    totalUnread += f.unreadCount;
    if (f.lastSyncSec > latestSync) latestSync = f.lastSyncSec;
  }
  char hdrRight[48];
  const std::string ago = formatAgeAgo(latestSync);
  if (ago.empty()) std::snprintf(hdrRight, sizeof(hdrRight), "%lu new", static_cast<unsigned long>(totalUnread));
  else std::snprintf(hdrRight, sizeof(hdrRight), "%lu new · %s", static_cast<unsigned long>(totalUnread), ago.c_str());
  const int hrw = renderer.getTextWidth(UI_10_FONT_ID, hdrRight);
  renderer.drawText(UI_10_FONT_ID, W - 20 - hrw, 26, hdrRight, true);
  renderer.drawLine(16, 54, W - 16, 54, 2, true);

  if (view_ == View::FEEDS) {
    int y = 66;
    if (!statusMsg_.empty()) {
      renderer.drawText(UI_10_FONT_ID, 20, y, fitTextWidth(renderer, UI_10_FONT_ID, statusMsg_, W - 40).c_str(), true,
                        EpdFontFamily::BOLD);
      y += 28;
    }
    const int totalRows = 2 + static_cast<int>(feeds_.size());
    const int maxRows = std::max(4, (H - y - 96) / 52);
    const int startRow = (feedRow_ / maxRows) * maxRows;
    for (int r = startRow; r < totalRows && r < startRow + maxRows; ++r) {
      const bool sel = (r == feedRow_);
      if (sel) renderer.fillRect(16, y - 4, W - 32, 46, true);
      if (r == 0) {
        renderer.drawText(UI_12_FONT_ID, 26, y, "[ Sync All Feeds (Wi-Fi) ]", !sel, EpdFontFamily::BOLD);
      } else if (r == 1) {
        char au[40];
        std::snprintf(au, sizeof(au), "[ All Unread (%lu) ]", static_cast<unsigned long>(totalUnread));
        renderer.drawText(UI_12_FONT_ID, 26, y, au, !sel, EpdFontFamily::BOLD);
      } else {
        const auto& fd = feeds_[r - 2];
        const bool hasErr = !fd.lastError.empty() && fd.lastError != "OK";
        const std::string label = (hasErr ? "! " : "") + fd.name;
        const std::string title = fitTextWidth(renderer, UI_12_FONT_ID, label, W - 150, EpdFontFamily::BOLD);
        renderer.drawText(UI_12_FONT_ID, 26, y, title.c_str(), !sel, EpdFontFamily::BOLD);

        // Filled pill badge for unread count
        char badge[16];
        std::snprintf(badge, sizeof(badge), "%u", static_cast<unsigned>(fd.unreadCount));
        const int bw = std::max(26, renderer.getTextWidth(UI_10_FONT_ID, badge, EpdFontFamily::BOLD) + 14);
        const int bx = W - 26 - bw;
        if (fd.unreadCount > 0) {
          renderer.fillRoundedRect(bx, y + 2, bw, 24, 10, sel ? Color::White : Color::Black);
          const int tw = renderer.getTextWidth(UI_10_FONT_ID, badge, EpdFontFamily::BOLD);
          renderer.drawText(UI_10_FONT_ID, bx + (bw - tw) / 2, y + 4, badge, sel, EpdFontFamily::BOLD);
        } else {
          renderer.drawText(UI_10_FONT_ID, bx + 6, y + 4, "0", !sel);
        }
      }
      y += 52;
    }
    renderer.drawText(UI_10_FONT_ID, 20, H - 84, "Web: http://<ip>/rss | Hold Select: Mark Read", true);
    const auto labels = mappedInput.mapLabels("Back", feedRow_ == 0 ? "Sync" : "Open", "Prev", "Next");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  } else if (view_ == View::ARTICLES) {
    const std::string fname =
        allUnreadMode_ ? "All Unread" : ((feedRow_ >= 2 && feedRow_ - 2 < static_cast<int>(feeds_.size())) ? feeds_[feedRow_ - 2].name : "");
    const int rowH = 104;
    const int cardH = 92;
    const int listTop = 98;
    const int maxVisible = std::max(3, (H - listTop - 92) / rowH);
    const int totalListPages = std::max(1, (static_cast<int>(articles_.size()) + maxVisible - 1) / maxVisible);
    const int curListPage = (articleIdx_ / maxVisible) + 1;

    renderer.drawText(UI_10_FONT_ID, 20, 62, fitTextWidth(renderer, UI_10_FONT_ID, fname, W - 120).c_str(), true,
                      EpdFontFamily::BOLD);
    char pgSub[24];
    std::snprintf(pgSub, sizeof(pgSub), "Page %d/%d", curListPage, totalListPages);
    const int psw = renderer.getTextWidth(UI_10_FONT_ID, pgSub);
    renderer.drawText(UI_10_FONT_ID, W - 20 - psw, 62, pgSub, true);
    renderer.drawLine(16, 86, W - 16, 86, 1, true);

    if (articles_.empty()) {
      renderer.drawText(UI_12_FONT_ID, 20, 118, allUnreadMode_ ? "All caught up!" : "No cached articles yet.", true);
      renderer.drawText(UI_10_FONT_ID, 20, 152, "Go Back and select [ Sync All Feeds ].", true);
    } else {
      const int start = (articleIdx_ / maxVisible) * maxVisible;
      int y = listTop;
      for (int i = start; i < static_cast<int>(articles_.size()) && i < start + maxVisible; ++i) {
        const auto& a = articles_[i];
        const bool sel = (i == articleIdx_);
        const auto style = a.isRead ? EpdFontFamily::REGULAR : EpdFontFamily::BOLD;
        if (sel) {
          renderer.fillRoundedRect(16, y, W - 32, cardH, 8, Color::Black);
        } else {
          renderer.drawLine(24, y + cardH + 5, W - 24, y + cardH + 5, 1, true);
        }

        if (!a.isRead) renderer.fillRoundedRect(28, y + 17, 8, 8, 4, sel ? Color::White : Color::Black);
        std::string l1, l2;
        wrapTwoLines(renderer, UI_12_FONT_ID, a.title, W - 72, style, l1, l2);
        renderer.drawText(UI_12_FONT_ID, 44, y + 10, l1.c_str(), !sel, style);
        if (!l2.empty()) renderer.drawText(UI_12_FONT_ID, 44, y + 36, l2.c_str(), !sel, style);

        const int mins = std::max(1, static_cast<int>(a.bodyLen / 900));
        char meta[96];
        std::snprintf(meta, sizeof(meta), "%s%s%s · ~%dm", a.isStarred ? "* " : "",
                      allUnreadMode_ ? (a.sourceName + " · ").c_str() : "",
                      a.date.empty() ? "Cached" : a.date.c_str(), mins);
        renderer.drawText(UI_10_FONT_ID, 44, y + 66, fitTextWidth(renderer, UI_10_FONT_ID, meta, W - 72).c_str(), !sel);
        y += rowH;
      }
    }
    renderer.drawText(UI_10_FONT_ID, 20, H - 80, "Left: Read/Unread | Right: Star", true);
    const auto labels = mappedInput.mapLabels("Back", "Read", "Prev", "Next");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  } else if (showQr_) {
    const auto& art = articles_[articleIdx_];
    renderer.drawCenteredText(UI_12_FONT_ID, 74, "Open Article on Phone", true, EpdFontFamily::BOLD);
    const int qrSize = std::min(W - 100, 260);
    QrUtils::drawQrCode(renderer, Rect{(W - qrSize) / 2, 124, qrSize, qrSize}, art.link);
    renderer.drawCenteredText(UI_10_FONT_ID, 124 + qrSize + 20,
                              fitTextWidth(renderer, UI_10_FONT_ID, art.link, W - 40).c_str(), true);
    const auto labels = mappedInput.mapLabels("Back", "Close", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  } else {
    const auto& art = articles_[articleIdx_];
    const std::string t = fitTextWidth(renderer, UI_10_FONT_ID, art.title, W - 44, EpdFontFamily::BOLD);
    renderer.drawText(UI_10_FONT_ID, 20, 62, t.c_str(), true, EpdFontFamily::BOLD);
    renderer.drawLine(16, 86, W - 16, 86, 1, true);

    const int fontId = readerFontId();
    const int lineH = renderer.getLineHeight(fontId) + 4;
    const int startLine = pageIdx_ * linesPerPage_;
    int y = 96;
    for (int i = 0; i < linesPerPage_ && (startLine + i) < static_cast<int>(wrappedLines_.size()); ++i) {
      renderer.drawText(fontId, 20, y, wrappedLines_[startLine + i].c_str(), true);
      y += lineH;
    }

    const int totalPages = std::max(1, (static_cast<int>(wrappedLines_.size()) + linesPerPage_ - 1) / linesPerPage_);
    // Progress bar
    const int barW = W - 40;
    renderer.drawRect(20, H - 90, barW, 6, 1, true);
    const int fillW = (barW * (pageIdx_ + 1)) / totalPages;
    if (fillW > 2) renderer.fillRect(20, H - 90, fillW, 6, true);

    static const char* kFontLabels[4] = {"S", "Reader", "L", "XL"};
    char pg[72];
    if (pageIdx_ + 1 == totalPages && articleIdx_ + 1 < static_cast<int>(articles_.size())) {
      std::snprintf(pg, sizeof(pg), "Pg %d/%d · Right: Next Art | Font:%s", pageIdx_ + 1, totalPages,
                    kFontLabels[fontStep_]);
    } else {
      std::snprintf(pg, sizeof(pg), "Art %d/%d | Pg %d/%d | Font:%s", articleIdx_ + 1,
                    static_cast<int>(articles_.size()), pageIdx_ + 1, totalPages, kFontLabels[fontStep_]);
    }
    renderer.drawText(UI_10_FONT_ID, 20, H - 78, pg, true);
    const auto labels = mappedInput.mapLabels("Back", "Font", "PrevPg", "NextPg");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }

  renderer.displayBuffer(fullRefreshNext_ ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  fullRefreshNext_ = false;
}
