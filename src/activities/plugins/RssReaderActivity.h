#pragma once

#include <GfxRenderer.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "RssStore.h"
#include "activities/Activity.h"

class RssReaderActivity final : public Activity {
 public:
  explicit RssReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool autoSync = false);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  enum class View { FEEDS, ARTICLES, READER };

  struct ArticleMeta {
    int feedIdx = 0;
    int localIdx = 0;
    uint64_t idHash = 0;
    uint64_t syncedSec = 0;
    std::string sourceName;
    std::string title;
    std::string date;
    std::string link;
    uint32_t bodyOffset = 0;
    uint16_t bodyLen = 0;
    bool isRead = false;
    bool isStarred = false;
  };

  View view_ = View::FEEDS;
  bool autoSync_ = false;
  bool syncing_ = false;
  bool syncPending_ = false;
  bool showQr_ = false;
  bool allUnreadMode_ = false;
  bool confirmHoldHandled_ = false;
  int syncDone_ = 0;
  int syncTotal_ = 0;
  std::string syncFeedName_;
  std::string statusMsg_;

  std::vector<rss::FeedConfig> feeds_;
  int feedRow_ = 0;  // 0 = Sync, 1 = All Unread, 2..N+1 = feeds_[feedRow_ - 2]

  std::vector<ArticleMeta> articles_;
  int articleIdx_ = 0;

  std::string currentBody_;
  std::vector<std::string> wrappedLines_;
  std::unordered_map<uint64_t, int> savedPages_;
  int pageIdx_ = 0;
  int linesPerPage_ = 16;
  int fontStep_ = 1;  // 0=10pt, 1=12pt, 2=14pt, 3=16pt
  int pageTurns_ = 0;
  bool fullRefreshNext_ = true;

  int readerFontId() const;
  void loadFeeds();
  void loadFeedArticles(int feedIdx);
  void loadAllUnreadArticles();
  void openArticle(int idx);
  void setArticleRead(int idx, bool read);
  void toggleArticleStar(int idx);
  void paginateCurrentArticle();

  void startSync();
  void onWifiComplete(bool connected);
  void syncAllFeeds();
  void prefetchFullArticles(int feedIdx);
  bool parseAndMergeFeed(int feedIdx, const std::string& xmlPath, uint16_t& outTotal, uint16_t& outUnread,
                         uint16_t& outNew, std::string* errOut = nullptr) const;
};
