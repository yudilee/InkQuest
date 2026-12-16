#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Extracts readable article text from an HTML byte stream without building a
// DOM. The caller can feed arbitrary chunks (from SD or the network) and stop
// once done() becomes true. Memory use is bounded by maxBytes plus parser
// bookkeeping, so large news pages never have to fit on the heap.
class HtmlArticleExtractor {
 public:
  explicit HtmlArticleExtractor(size_t maxBytes = 8192);

  void feed(const char* data, size_t len);
  // Returns normalized, entity-decoded text. Call once after feed().
  std::string finish();
  bool done() const { return done_; }
  // True when the extractor found a <main>/<article> region. False means the
  // caller only has the paragraph fallback.
  bool usedRegion() const { return selected_; }

 private:
  enum class State : uint8_t { Text, TagStart, TagName, TagRest, Declaration, Comment, RawSkip };

  void handleTextChar(char c);
  void handleStartTag(const std::string& tag);
  void handleEndTag(const std::string& tag);
  void appendBreak();
  void processTag() {
    if (limitReached_) done_ = true;
  }
  static bool isSkipTag(const std::string& tag);
  static bool isRawSkipTag(const std::string& tag);
  static bool isBreakTag(const std::string& tag);

  size_t maxBytes_;
  std::string text_;
  std::string tag_;
  std::string declaration_;
  std::string regionTag_;
  std::string rawClose_;
  std::vector<std::string> skipStack_;
  State state_ = State::Text;
  size_t regionDepth_ = 0;
  size_t rawMatch_ = 0;
  uint8_t commentDashes_ = 0;
  bool closingTag_ = false;
  bool selected_ = false;
  bool fallbackInParagraph_ = false;
  bool pendingSpace_ = false;
  bool limitReached_ = false;
  bool done_ = false;
};
