#pragma once

#include <HalStorage.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace rss {

constexpr char kRssDir[] = "/.crosspoint/rss";
constexpr char kFeedsUserPath[] = "/rss/feeds.txt";
constexpr char kFeedsDefaultPath[] = "/.crosspoint/rss/feeds.txt";
constexpr char kDatMagic2[4] = {'R', 'S', 'S', '2'};
constexpr uint16_t kMaxArticlesPerFeed = 40;
constexpr size_t kMaxFullArticleBytes = 8192;

struct FeedConfig {
  std::string name;
  std::string url;
  uint16_t maxItems = 20;
  bool fetchFull = true;
  uint16_t keepDays = 7;
  uint16_t cachedCount = 0;
  uint16_t unreadCount = 0;
  uint64_t lastSyncSec = 0;
  std::string lastError;
};

inline std::string trimCopy(const std::string& s) {
  size_t b = 0;
  while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
  size_t e = s.size();
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
  return s.substr(b, e - b);
}

inline uint64_t fnv1a64(const std::string& s) {
  uint64_t h = 14695981039346656037ULL;
  for (unsigned char c : s) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  return h;
}

inline std::string datPathForIndex(int idx) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%s/feed_%d.dat", kRssDir, idx);
  return buf;
}

inline std::string fullTextPathForIndex(int idx, uint64_t idHash) {
  char buf[80];
  std::snprintf(buf, sizeof(buf), "%s/full_%d_%016llx.txt", kRssDir, idx,
                static_cast<unsigned long long>(idHash));
  return buf;
}

inline bool hasFullArticleText(int idx, uint64_t idHash) {
  return Storage.exists(fullTextPathForIndex(idx, idHash).c_str());
}

inline bool loadFullArticleText(int idx, uint64_t idHash, std::string& out) {
  out.clear();
  HalFile f;
  if (!Storage.openFileForRead("RSS", fullTextPathForIndex(idx, idHash).c_str(), f)) return false;
  char buf[512];
  while (out.size() < kMaxFullArticleBytes) {
    const size_t want = std::min(sizeof(buf), kMaxFullArticleBytes - out.size());
    const int n = f.read(buf, want);
    if (n <= 0) break;
    out.append(buf, static_cast<size_t>(n));
  }
  f.close();
  return !out.empty();
}

inline bool saveFullArticleText(int idx, uint64_t idHash, const std::string& text) {
  if (text.empty()) return false;
  HalFile f;
  if (!Storage.openFileForWrite("RSS", fullTextPathForIndex(idx, idHash).c_str(), f)) return false;
  const size_t len = std::min(text.size(), kMaxFullArticleBytes);
  const bool ok = f.write(text.data(), len) == len;
  f.close();
  if (!ok) Storage.remove(fullTextPathForIndex(idx, idHash).c_str());
  return ok;
}

inline std::string readMaskPathForIndex(int idx) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%s/feed_%d.read", kRssDir, idx);
  return buf;
}

inline std::string starMaskPathForIndex(int idx) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%s/feed_%d.star", kRssDir, idx);
  return buf;
}

inline std::string metaPathForIndex(int idx) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%s/feed_%d.meta", kRssDir, idx);
  return buf;
}

inline std::string hashesPathForIndex(int idx) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%s/feed_%d.hsh", kRssDir, idx);
  return buf;
}

inline uint64_t loadMask64(const std::string& path) {
  HalFile f;
  if (!Storage.openFileForRead("RSS", path.c_str(), f)) return 0;
  uint64_t mask = 0;
  const int n = f.read(&mask, 8);
  if (n == 4) mask &= 0xFFFFFFFFULL;  // upgrade legacy 4-byte .read
  else if (n != 8) mask = 0;
  f.close();
  return mask;
}

inline void saveMask64(const std::string& path, uint64_t mask) {
  HalFile f;
  if (!Storage.openFileForWrite("RSS", path.c_str(), f)) return;
  f.write(&mask, 8);
  f.close();
}

inline void loadFeedMeta(int idx, uint64_t& outSyncSec, std::string& outErr) {
  outSyncSec = 0;
  outErr.clear();
  HalFile f;
  if (!Storage.openFileForRead("RSS", metaPathForIndex(idx).c_str(), f)) return;
  f.read(&outSyncSec, 8);
  uint16_t eLen = 0;
  if (f.read(&eLen, 2) == 2 && eLen > 0 && eLen <= 128) {
    outErr.resize(eLen);
    f.read(&outErr[0], eLen);
  }
  f.close();
}

inline void saveFeedMeta(int idx, uint64_t syncSec, const std::string& err) {
  HalFile f;
  if (!Storage.openFileForWrite("RSS", metaPathForIndex(idx).c_str(), f)) return;
  f.write(&syncSec, 8);
  const uint16_t eLen = static_cast<uint16_t>(std::min<size_t>(err.size(), 128));
  f.write(&eLen, 2);
  if (eLen > 0) f.write(err.data(), eLen);
  f.close();
}

inline void readFeedCounts(int idx, uint16_t& outTotal, uint16_t& outUnread) {
  outTotal = 0;
  outUnread = 0;
  HalFile f;
  if (!Storage.openFileForRead("RSS", datPathForIndex(idx).c_str(), f)) return;
  char magic[4];
  uint16_t count = 0;
  if (f.read(magic, 4) != 4 || std::memcmp(magic, kDatMagic2, 4) != 0 || f.read(&count, 2) != 2) {
    f.close();
    return;
  }
  f.close();
  outTotal = std::min<uint16_t>(count, kMaxArticlesPerFeed);
  const uint64_t mask = loadMask64(readMaskPathForIndex(idx));
  for (uint16_t i = 0; i < outTotal; ++i) {
    if ((mask & (1ULL << i)) == 0) ++outUnread;
  }
}

inline void loadFeedsConfig(std::vector<FeedConfig>& out) {
  out.clear();
  Storage.mkdir(kRssDir);
  std::string path = Storage.exists(kFeedsUserPath) ? kFeedsUserPath : kFeedsDefaultPath;
  if (!Storage.exists(path.c_str())) {
    HalFile wf;
    if (Storage.openFileForWrite("RSS", kFeedsDefaultPath, wf)) {
      const char* defaults =
          "# One feed per line: Name|URL|max=20,full=1,keep=7\n"
          "Hacker News|https://hnrss.org/frontpage|max=20,full=1,keep=7\n"
          "NPR News|https://feeds.npr.org/1001/rss.xml|max=20,full=1,keep=7\n"
          "BBC World|https://feeds.bbci.co.uk/news/world/rss.xml|max=20,full=1,keep=7\n";
      wf.write(defaults, std::strlen(defaults));
      wf.close();
    }
    path = kFeedsDefaultPath;
  }

  HalFile rf;
  if (!Storage.openFileForRead("RSS", path.c_str(), rf)) return;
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
    const size_t sep1 = line.find('|');
    if (sep1 != std::string::npos) {
      cfg.name = trimCopy(line.substr(0, sep1));
      const size_t sep2 = line.find('|', sep1 + 1);
      if (sep2 != std::string::npos) {
        cfg.url = trimCopy(line.substr(sep1 + 1, sep2 - (sep1 + 1)));
        const std::string opts = line.substr(sep2 + 1);
        size_t p = opts.find("max=");
        if (p != std::string::npos) cfg.maxItems = static_cast<uint16_t>(std::clamp(std::atoi(opts.c_str() + p + 4), 5, 40));
        p = opts.find("full=");
        if (p != std::string::npos) cfg.fetchFull = (std::atoi(opts.c_str() + p + 5) != 0);
        p = opts.find("keep=");
        if (p != std::string::npos) cfg.keepDays = static_cast<uint16_t>(std::clamp(std::atoi(opts.c_str() + p + 5), 1, 90));
      } else {
        cfg.url = trimCopy(line.substr(sep1 + 1));
      }
    } else {
      cfg.url = line;
      cfg.name = line;
    }
    if (cfg.url.empty()) continue;
    const int idx = static_cast<int>(out.size());
    readFeedCounts(idx, cfg.cachedCount, cfg.unreadCount);
    loadFeedMeta(idx, cfg.lastSyncSec, cfg.lastError);
    out.push_back(std::move(cfg));
  }
}

}  // namespace rss
