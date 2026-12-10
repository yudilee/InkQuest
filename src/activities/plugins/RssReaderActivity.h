#pragma once

#include <GfxRenderer.h>

#include <cstdint>
#include <string>
#include <vector>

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

  struct FeedConfig {
    std::string name;
    std::string url;
    uint16_t cachedCount = 0;
    uint16_t unreadCount = 0;
  };

  struct ArticleMeta {
    std::string title;
    std::string date;
    std::string link;
    uint32_t flagsOffset = 0;
    uint32_t bodyOffset = 0;
    uint16_t bodyLen = 0;
    bool isRead = false;
  };

  View view_ = View::FEEDS;
  bool autoSync_ = false;
  bool syncing_ = false;
  std::string statusMsg_;

  std::vector<FeedConfig> feeds_;
  int feedRow_ = 0;  // 0 = [Sync All Feeds], 1..N = feeds_[feedRow_ - 1]

  std::vector<ArticleMeta> articles_;
  int articleIdx_ = 0;

  std::string currentBody_;
  std::vector<std::string> wrappedLines_;
  int pageIdx_ = 0;
  int linesPerPage_ = 18;
  bool largeFont_ = true;  // true = UI_12_FONT_ID, false = UI_10_FONT_ID
  bool fullRefreshNext_ = true;

  void loadFeedsConfig();
  void loadFeedArticles(int feedIdx);
  void openArticle(int idx);
  void markArticleRead(int idx);
  void paginateCurrentArticle();

  void startSync();
  void onWifiComplete(bool connected);
  void syncAllFeeds();
  bool parseRssXmlToDat(const std::string& xmlPath, const std::string& datPath, uint16_t& outCount,
                        uint16_t& outUnread, bool fetchShortLinks) const;
};
