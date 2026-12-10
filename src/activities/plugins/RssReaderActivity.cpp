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

#include "SilentRestart.h"
#include "activities/ActivityManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"
#include "util/HtmlToPlainText.h"

namespace {
constexpr char kRssDir[] = "/.crosspoint/rss";
constexpr char kFeedsUserPath[] = "/rss/feeds.txt";
constexpr char kFeedsDefaultPath[] = "/.crosspoint/rss/feeds.txt";
constexpr char kTempXmlPath[] = "/.crosspoint/rss/tmp_feed.xml";
constexpr char kTempArtPath[] = "/.crosspoint/rss/tmp_art.html";
constexpr char kDatMagic2[4] = {'R', 'S', 'S', '2'};
constexpr uint16_t kMaxArticlesPerFeed = 20;
constexpr size_t kMaxBodyBytes = 4096;

std::string trimCopy(const std::string& s) {
  size_t b = 0;
  while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
  size_t e = s.size();
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
  return s.substr(b, e - b);
}

std::string toLowerAscii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string datPathForIndex(int idx) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%s/feed_%d.dat", kRssDir, idx);
  return buf;
}

std::string readMaskPathForIndex(int idx) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%s/feed_%d.read", kRssDir, idx);
  return buf;
}

uint32_t loadReadMask(int idx) {
  HalFile f;
  if (!Storage.openFileForRead("RSS", readMaskPathForIndex(idx), f)) return 0;
  uint32_t mask = 0;
  if (f.read(&mask, 4) != 4) mask = 0;
  f.close();
  return mask;
}

void saveReadMask(int idx, uint32_t mask) {
  HalFile f;
  if (!Storage.openFileForWrite("RSS", readMaskPathForIndex(idx), f)) return;
  f.write(&mask, 4);
  f.close();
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
    if (e != std::string::npos) return trimCopy(rawTag.substr(p + 1, e - (p + 1)));
  }
  return "";
}

void readFeedCounts(int idx, uint16_t& outTotal, uint16_t& outUnread) {
  outTotal = 0;
  outUnread = 0;
  HalFile f;
  if (!Storage.openFileForRead("RSS", datPathForIndex(idx), f)) return;
  char magic[4];
  uint16_t count = 0;
  if (f.read(magic, 4) != 4 || std::memcmp(magic, kDatMagic2, 4) != 0 || f.read(&count, 2) != 2) {
    f.close();
    return;
  }
  f.close();
  outTotal = std::min<uint16_t>(count, kMaxArticlesPerFeed);
  const uint32_t mask = loadReadMask(idx);
  for (uint16_t i = 0; i < outTotal; ++i) {
    if ((mask & (1u << i)) == 0) ++outUnread;
  }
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

std::string fetchShortArticleText(const std::string& url) {
  if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) return "";
  Storage.remove(kTempArtPath);
  HttpDownloader::DownloadOptions opts;
  opts.transport =
      (url.rfind("https://", 0) == 0) ? HttpDownloader::Transport::WOLFSSL : HttpDownloader::Transport::ESP_HTTP;
  opts.maxBytes = 32 * 1024;
  opts.maxAttempts = 1;
  if (HttpDownloader::downloadToFile(url, kTempArtPath, nullptr, nullptr, "", "", opts) != HttpDownloader::OK) {
    Storage.remove(kTempArtPath);
    return "";
  }
  HalFile f;
  if (!Storage.openFileForRead("RSS", kTempArtPath, f)) {
    Storage.remove(kTempArtPath);
    return "";
  }
  std::string raw;
  char buf[512];
  int n = 0;
  while ((n = f.read(buf, sizeof(buf))) > 0 && raw.size() < 24576) {
    raw.append(buf, static_cast<size_t>(n));
  }
  f.close();
  Storage.remove(kTempArtPath);
  std::string txt = trimCopy(htmlToPlainText(raw, '\0'));
  if (txt.size() > kMaxBodyBytes) txt.resize(kMaxBodyBytes);
  return txt;
}
}  // namespace

RssReaderActivity::RssReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool autoSync)
    : Activity("RssReader", renderer, mappedInput), autoSync_(autoSync) {}

void RssReaderActivity::onEnter() {
  Activity::onEnter();
  Storage.mkdir(kRssDir);
  loadFeedsConfig();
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

void RssReaderActivity::loadFeedsConfig() {
  feeds_.clear();
  std::string path = Storage.exists(kFeedsUserPath) ? kFeedsUserPath : kFeedsDefaultPath;
  if (!Storage.exists(path.c_str())) {
    HalFile wf;
    if (Storage.openFileForWrite("RSS", kFeedsDefaultPath, wf)) {
      const char* defaults =
          "# One feed per line: Name|URL (or just URL)\n"
          "Hacker News|https://hnrss.org/frontpage\n"
          "NPR News|https://feeds.npr.org/1001/rss.xml\n"
          "BBC World|https://feeds.bbci.co.uk/news/world/rss.xml\n";
      wf.write(defaults, std::strlen(defaults));
      wf.close();
    }
    path = kFeedsDefaultPath;
  }

  HalFile rf;
  if (!Storage.openFileForRead("RSS", path, rf)) return;
  std::string content;
  char buf[512];
  int n = 0;
  while ((n = rf.read(buf, sizeof(buf))) > 0 && content.size() < 16384) {
    content.append(buf, static_cast<size_t>(n));
  }
  rf.close();

  size_t pos = 0;
  while (pos < content.size()) {
    size_t nl = content.find('\n', pos);
    if (nl == std::string::npos) nl = content.size();
    std::string line = trimCopy(content.substr(pos, nl - pos));
    pos = nl + 1;
    if (line.empty() || line[0] == '#') continue;

    FeedConfig cfg;
    const size_t sep = line.find('|');
    if (sep != std::string::npos) {
      cfg.name = trimCopy(line.substr(0, sep));
      cfg.url = trimCopy(line.substr(sep + 1));
    } else {
      cfg.url = line;
      cfg.name = line;
    }
    if (cfg.url.empty()) continue;
    readFeedCounts(static_cast<int>(feeds_.size()), cfg.cachedCount, cfg.unreadCount);
    feeds_.push_back(std::move(cfg));
  }
  if (feedRow_ > static_cast<int>(feeds_.size())) feedRow_ = 0;
}

void RssReaderActivity::loadFeedArticles(int feedIdx) {
  articles_.clear();
  articleIdx_ = 0;
  if (feedIdx < 0 || feedIdx >= static_cast<int>(feeds_.size())) return;

  HalFile f;
  if (!Storage.openFileForRead("RSS", datPathForIndex(feedIdx), f)) return;
  char magic[4];
  uint16_t count = 0;
  if (f.read(magic, 4) != 4 || std::memcmp(magic, kDatMagic2, 4) != 0 || f.read(&count, 2) != 2) {
    f.close();
    return;
  }
  const uint32_t readMask = loadReadMask(feedIdx);
  for (uint16_t i = 0; i < count && i < kMaxArticlesPerFeed; ++i) {
    const uint32_t fOff = static_cast<uint32_t>(f.position());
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
    m.title = std::move(title);
    m.date = std::move(date);
    m.link = std::move(link);
    m.flagsOffset = fOff;
    m.bodyOffset = bOff;
    m.bodyLen = bLen;
    m.isRead = ((readMask & (1u << i)) != 0);
    articles_.push_back(std::move(m));
  }
  f.close();
}

void RssReaderActivity::markArticleRead(int idx) {
  if (idx < 0 || idx >= static_cast<int>(articles_.size()) || articles_[idx].isRead) return;
  articles_[idx].isRead = true;
  const int feedIdx = feedRow_ - 1;
  if (feedIdx >= 0 && feedIdx < static_cast<int>(feeds_.size())) {
    if (feeds_[feedIdx].unreadCount > 0) --feeds_[feedIdx].unreadCount;
    const uint32_t mask = loadReadMask(feedIdx) | (1u << idx);
    saveReadMask(feedIdx, mask);
  }
}

void RssReaderActivity::openArticle(int idx) {
  if (idx < 0 || idx >= static_cast<int>(articles_.size())) return;
  articleIdx_ = idx;
  markArticleRead(idx);

  currentBody_.clear();
  const auto& art = articles_[idx];
  if (art.bodyLen > 0) {
    HalFile f;
    if (Storage.openFileForRead("RSS", datPathForIndex(feedRow_ - 1), f)) {
      f.seek(art.bodyOffset);
      currentBody_.resize(art.bodyLen);
      const int rd = f.read(&currentBody_[0], art.bodyLen);
      if (rd >= 0) currentBody_.resize(static_cast<size_t>(rd));
      f.close();
    }
  }
  if (currentBody_.empty()) currentBody_ = "(No article text in feed.)";
  paginateCurrentArticle();
  pageIdx_ = 0;
  view_ = View::READER;
  fullRefreshNext_ = true;
  requestUpdate();
}

void RssReaderActivity::paginateCurrentArticle() {
  wrappedLines_.clear();
  const int fontId = largeFont_ ? UI_12_FONT_ID : UI_10_FONT_ID;
  const int maxW = renderer.getScreenWidth() - 40;
  const int bodyH = renderer.getScreenHeight() - 140;
  const int lineH = renderer.getLineHeight(fontId) + 4;
  linesPerPage_ = std::max(8, bodyH / std::max(14, lineH));

  // Prepend full wrapped title + date on Page 1
  std::string fullText;
  if (articleIdx_ >= 0 && articleIdx_ < static_cast<int>(articles_.size())) {
    fullText = articles_[articleIdx_].title + "\n";
    if (!articles_[articleIdx_].date.empty()) fullText += articles_[articleIdx_].date + "\n";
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
    statusMsg_ = "Connecting Wi-Fi...";
    requestUpdate();
    startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput, true),
                           [this](const ActivityResult& result) { onWifiComplete(!result.isCancelled); });
    return;
  }
#endif
  syncAllFeeds();
}

void RssReaderActivity::onWifiComplete(bool connected) {
  if (!connected) {
    syncing_ = false;
    statusMsg_ = "Wi-Fi cancelled/failed";
#ifndef SIMULATOR
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
#endif
    requestUpdate();
    return;
  }
  syncAllFeeds();
}

void RssReaderActivity::syncAllFeeds() {
  syncing_ = true;
  int okFeeds = 0;
  for (size_t i = 0; i < feeds_.size(); ++i) {
    char msg[64];
    std::snprintf(msg, sizeof(msg), "Syncing %u/%u...", static_cast<unsigned>(i + 1),
                  static_cast<unsigned>(feeds_.size()));
    statusMsg_ = msg;
    requestUpdate();

    Storage.remove(kTempXmlPath);
    HttpDownloader::DownloadOptions opts;
    opts.transport = (feeds_[i].url.rfind("https://", 0) == 0) ? HttpDownloader::Transport::WOLFSSL
                                                               : HttpDownloader::Transport::ESP_HTTP;
    opts.maxBytes = 256 * 1024;
    opts.maxAttempts = 3;
    const auto err = HttpDownloader::downloadToFile(feeds_[i].url, kTempXmlPath, nullptr, nullptr, "", "", opts);
    if (err == HttpDownloader::OK) {
      uint16_t cnt = 0, unread = 0;
      if (parseRssXmlToDat(kTempXmlPath, datPathForIndex(static_cast<int>(i)), cnt, unread, true)) {
        Storage.remove(readMaskPathForIndex(static_cast<int>(i)).c_str());
        feeds_[i].cachedCount = cnt;
        feeds_[i].unreadCount = unread;
        ++okFeeds;
      }
    } else {
      LOG_ERR("RSS", "Download failed (%d) for %s", static_cast<int>(err), feeds_[i].url.c_str());
    }
    Storage.remove(kTempXmlPath);
  }

#ifndef SIMULATOR
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
#endif
  syncing_ = false;
  char doneMsg[64];
  std::snprintf(doneMsg, sizeof(doneMsg), "Synced %d/%u feeds (Wi-Fi OFF)", okFeeds,
                static_cast<unsigned>(feeds_.size()));
  statusMsg_ = doneMsg;
  fullRefreshNext_ = true;
  requestUpdate();
}

bool RssReaderActivity::parseRssXmlToDat(const std::string& xmlPath, const std::string& datPath, uint16_t& outCount,
                                         uint16_t& outUnread, bool fetchShortLinks) const {
  outCount = 0;
  outUnread = 0;
  HalFile rf;
  if (!Storage.openFileForRead("RSS", xmlPath, rf)) return false;

  struct RawArt {
    std::string title;
    std::string date;
    std::string link;
    std::string body;
  };
  std::vector<RawArt> parsed;
  parsed.reserve(kMaxArticlesPerFeed);

  bool inItem = false;
  bool inTag = false;
  bool inCdata = false;
  std::string curTag;
  std::string activeField;
  std::string fieldBuf;
  RawArt cur;

  auto finishField = [&]() {
    if (!inItem || activeField.empty()) {
      fieldBuf.clear();
      activeField.clear();
      return;
    }
    if (activeField == "title") {
      if (cur.title.empty()) cur.title = trimCopy(htmlToPlainText(fieldBuf, '\0'));
    } else if (activeField == "link") {
      if (cur.link.empty()) cur.link = trimCopy(fieldBuf);
    } else if (activeField == "pubdate" || activeField == "updated" || activeField == "published") {
      if (cur.date.empty()) {
        cur.date = trimCopy(htmlToPlainText(fieldBuf, '\0'));
        if (cur.date.size() > 22) cur.date.resize(22);
      }
    } else if (activeField == "content:encoded" || activeField == "content" || activeField == "description" ||
               activeField == "summary") {
      std::string txt = trimCopy(htmlToPlainText(fieldBuf, '\0'));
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
  while ((rd = rf.read(chunk, sizeof(chunk))) > 0 && parsed.size() < kMaxArticlesPerFeed) {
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
          std::string tag = trimCopy(curTag);
          const size_t sp = tag.find_first_of(" \t\r\n");
          if (sp != std::string::npos) tag.resize(sp);
          tag = toLowerAscii(tag);

          if (tag == "item" || tag == "entry") {
            inItem = true;
            cur = RawArt{};
            activeField.clear();
            fieldBuf.clear();
          } else if (tag == "/item" || tag == "/entry") {
            finishField();
            if (!cur.title.empty()) parsed.push_back(std::move(cur));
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

  if (fetchShortLinks) {
    int fetched = 0;
    for (auto& a : parsed) {
      if (fetched >= 5) break;
      if (a.body.size() < 240 && !a.link.empty()) {
        std::string full = fetchShortArticleText(a.link);
        if (full.size() > a.body.size()) a.body = std::move(full);
        ++fetched;
      }
    }
  }

  HalFile wf;
  if (!Storage.openFileForWrite("RSS", datPath, wf)) return false;
  wf.write(kDatMagic2, 4);
  const uint16_t count = static_cast<uint16_t>(parsed.size());
  wf.write(&count, 2);
  for (const auto& a : parsed) {
    const uint8_t flags = 0;  // unread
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
  outCount = count;
  outUnread = count;
  return true;
}

void RssReaderActivity::loop() {
  if (syncing_) return;
  using B = MappedInputManager::Button;

  if (mappedInput.wasReleased(B::Back)) {
    if (view_ == View::READER) {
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
    const int totalRows = 1 + static_cast<int>(feeds_.size());
    if (mappedInput.wasReleased(B::Up) || mappedInput.wasReleased(B::PageBack)) {
      feedRow_ = (feedRow_ + totalRows - 1) % totalRows;
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Down) || mappedInput.wasReleased(B::PageForward)) {
      feedRow_ = (feedRow_ + 1) % totalRows;
      requestUpdate();
    } else if (mappedInput.wasReleased(B::Right)) {
      startSync();
    } else if (mappedInput.wasReleased(B::Confirm)) {
      if (feedRow_ == 0) {
        startSync();
      } else {
        loadFeedArticles(feedRow_ - 1);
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
    } else if (mappedInput.wasReleased(B::Confirm)) {
      openArticle(articleIdx_);
    }
    return;
  }

  // View::READER
  const int totalPages = std::max(1, (static_cast<int>(wrappedLines_.size()) + linesPerPage_ - 1) / linesPerPage_);
  if (mappedInput.wasReleased(B::PageBack) || mappedInput.wasReleased(B::Up)) {
    if (pageIdx_ > 0) {
      --pageIdx_;
      requestUpdate();
    }
  } else if (mappedInput.wasReleased(B::PageForward) || mappedInput.wasReleased(B::Down)) {
    if (pageIdx_ + 1 < totalPages) {
      ++pageIdx_;
      requestUpdate();
    }
  } else if (mappedInput.wasReleased(B::Confirm)) {
    largeFont_ = !largeFont_;
    paginateCurrentArticle();
    const int newPages = std::max(1, (static_cast<int>(wrappedLines_.size()) + linesPerPage_ - 1) / linesPerPage_);
    if (pageIdx_ >= newPages) pageIdx_ = newPages - 1;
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

  renderer.drawText(UI_12_FONT_ID, 20, 22, "RSS Reader (Offline)", true, EpdFontFamily::BOLD);
  renderer.drawLine(16, 54, W - 16, 54, 2, true);

  if (view_ == View::FEEDS) {
    int y = 66;
    if (!statusMsg_.empty()) {
      renderer.drawText(UI_10_FONT_ID, 20, y, statusMsg_.c_str(), true, EpdFontFamily::BOLD);
      y += 28;
    }
    const int totalRows = 1 + static_cast<int>(feeds_.size());
    const int maxRows = std::max(4, (H - y - 96) / 52);
    const int startRow = (feedRow_ / maxRows) * maxRows;
    for (int r = startRow; r < totalRows && r < startRow + maxRows; ++r) {
      const bool sel = (r == feedRow_);
      if (sel) renderer.fillRect(16, y - 4, W - 32, 46, true);
      if (r == 0) {
        renderer.drawText(UI_12_FONT_ID, 26, y, "[ Sync All Feeds (Wi-Fi) ]", !sel, EpdFontFamily::BOLD);
      } else {
        const auto& fd = feeds_[r - 1];
        const std::string title = fitTextWidth(renderer, UI_12_FONT_ID, fd.name, W - 165, EpdFontFamily::BOLD);
        renderer.drawText(UI_12_FONT_ID, 26, y, title.c_str(), !sel, EpdFontFamily::BOLD);
        char cnt[32];
        std::snprintf(cnt, sizeof(cnt), "%u new / %u", static_cast<unsigned>(fd.unreadCount),
                      static_cast<unsigned>(fd.cachedCount));
        const int cw = renderer.getTextWidth(UI_10_FONT_ID, cnt);
        renderer.drawText(UI_10_FONT_ID, W - 26 - cw, y + 4, cnt, !sel);
      }
      y += 52;
    }
    renderer.drawText(UI_10_FONT_ID, 20, H - 84, "Web Editor: /rss | SD: /rss/feeds.txt", true);
    const auto labels = mappedInput.mapLabels("Back", feedRow_ == 0 ? "Sync" : "Open", "Prev", "Next");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  } else if (view_ == View::ARTICLES) {
    const int fi = feedRow_ - 1;
    const char* fname = (fi >= 0 && fi < static_cast<int>(feeds_.size())) ? feeds_[fi].name.c_str() : "";
    renderer.drawText(UI_10_FONT_ID, 20, 62,
                      fitTextWidth(renderer, UI_10_FONT_ID, fname, W - 40, EpdFontFamily::BOLD).c_str(), true,
                      EpdFontFamily::BOLD);
    if (articles_.empty()) {
      renderer.drawText(UI_12_FONT_ID, 20, 110, "No cached articles yet.", true);
      renderer.drawText(UI_10_FONT_ID, 20, 144, "Go Back and select [ Sync All Feeds ].", true);
    } else {
      const int maxVisible = std::max(4, (H - 170) / 60);
      const int start = (articleIdx_ / maxVisible) * maxVisible;
      int y = 94;
      for (int i = start; i < static_cast<int>(articles_.size()) && i < start + maxVisible; ++i) {
        const bool sel = (i == articleIdx_);
        const auto style = articles_[i].isRead ? EpdFontFamily::REGULAR : EpdFontFamily::BOLD;
        if (sel) renderer.fillRect(16, y - 4, W - 32, 54, true);
        const std::string prefix = articles_[i].isRead ? "  " : "* ";
        const std::string t = fitTextWidth(renderer, UI_12_FONT_ID, prefix + articles_[i].title, W - 52, style);
        renderer.drawText(UI_12_FONT_ID, 24, y, t.c_str(), !sel, style);
        if (!articles_[i].date.empty()) {
          renderer.drawText(UI_10_FONT_ID, 24, y + 26, articles_[i].date.c_str(), !sel);
        }
        y += 60;
      }
    }
    const auto labels = mappedInput.mapLabels("Back", "Read", "Prev", "Next");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  } else {
    const auto& art = articles_[articleIdx_];
    const std::string t = fitTextWidth(renderer, UI_10_FONT_ID, art.title, W - 44, EpdFontFamily::BOLD);
    renderer.drawText(UI_10_FONT_ID, 20, 62, t.c_str(), true, EpdFontFamily::BOLD);
    renderer.drawLine(16, 86, W - 16, 86, 1, true);

    const int fontId = largeFont_ ? UI_12_FONT_ID : UI_10_FONT_ID;
    const int lineH = renderer.getLineHeight(fontId) + 4;
    const int startLine = pageIdx_ * linesPerPage_;
    int y = 96;
    for (int i = 0; i < linesPerPage_ && (startLine + i) < static_cast<int>(wrappedLines_.size()); ++i) {
      renderer.drawText(fontId, 20, y, wrappedLines_[startLine + i].c_str(), true);
      y += lineH;
    }

    const int totalPages = std::max(1, (static_cast<int>(wrappedLines_.size()) + linesPerPage_ - 1) / linesPerPage_);
    char pg[64];
    std::snprintf(pg, sizeof(pg), "Art %d/%d | Pg %d/%d | Font:%s", articleIdx_ + 1,
                  static_cast<int>(articles_.size()), pageIdx_ + 1, totalPages, largeFont_ ? "L" : "S");
    renderer.drawText(UI_10_FONT_ID, 20, H - 78, pg, true);
    const auto labels = mappedInput.mapLabels("Back", "Font", "PrevPg", "NextPg");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }

  renderer.displayBuffer(fullRefreshNext_ ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  fullRefreshNext_ = false;
}
