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
  };

  struct ArticleMeta {
    std::string title;
    std::string date;
    uint32_t bodyOffset = 0;
    uint16_t bodyLen = 0;
  };

  View view_ = View::FEEDS;
  bool autoSync_ = false;
  bool syncing_ = false;
  std::string statusMsg_;

  std::vector<FeedConfig> feeds_;
  int feedIdx_ = 0;

  std::vector<ArticleMeta> articles_;
  int articleIdx_ = 0;

  std::vector<std::string> wrappedLines_;
  int pageIdx_ = 0;
  int linesPerPage_ = 18;
  bool fullRefreshNext_ = true;

  void loadFeedsConfig();
  void loadFeedArticles(int idx);
  void openArticle(int idx);
  void paginateBody(const std::string& body);

  void startSync();
  void onWifiComplete(bool connected);
  void syncAllFeeds();
  bool parseRssXmlToDat(const std::string& xmlPath, const std::string& datPath, uint16_t& outCount) const;
};
