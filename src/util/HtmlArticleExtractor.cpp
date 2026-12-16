#include "HtmlArticleExtractor.h"

#include <cctype>

#include "HtmlToPlainText.h"

namespace {

constexpr const char* kSkipTags[] = {"nav",   "header", "footer", "aside", "form",
                                     "iframe", "noscript", "template", "button", "select", "textarea"};

constexpr const char* kBreakTags[] = {"p", "h1", "h2", "h3", "h4", "h5", "h6",
                                      "li", "tr", "blockquote", "pre"};

bool isAsciiSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

void trimInPlace(std::string& text) {
  size_t b = 0;
  while (b < text.size() && isAsciiSpace(text[b])) ++b;
  size_t e = text.size();
  while (e > b && isAsciiSpace(text[e - 1])) --e;
  if (b > 0 || e < text.size()) text = text.substr(b, e - b);
}

void trimUtf8Tail(std::string& text, size_t maxBytes) {
  if (text.size() <= maxBytes) return;
  text.resize(maxBytes);
  while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) text.pop_back();
}

// Collapses HTML source whitespace while keeping the paragraph breaks the
// extractor emitted as single newlines. U+00A0 (UTF-8 C2 A0) becomes a normal
// space so it renders on fonts that lack the non-breaking-space glyph.
void normalizeDecodedText(std::string& text) {
  std::string out;
  out.reserve(text.size());
  bool pendingSpace = false;
  for (size_t i = 0; i < text.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c == 0xC2 && i + 1 < text.size() && static_cast<unsigned char>(text[i + 1]) == 0xA0) {
      pendingSpace = true;
      ++i;
      continue;
    }
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (c == '\n') {
        while (!out.empty() && out.back() == ' ') out.pop_back();
        if (!out.empty() && out.back() != '\n') out.push_back('\n');
        pendingSpace = false;
      } else {
        pendingSpace = true;
      }
      continue;
    }
    if (pendingSpace && !out.empty() && out.back() != '\n') out.push_back(' ');
    pendingSpace = false;
    out.push_back(static_cast<char>(c));
  }
  while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
  text.swap(out);
}

}  // namespace

HtmlArticleExtractor::HtmlArticleExtractor(const size_t maxBytes) : maxBytes_(maxBytes) {
  text_.reserve(maxBytes);
  skipStack_.reserve(8);
}

bool HtmlArticleExtractor::isSkipTag(const std::string& tag) {
  for (const char* skip : kSkipTags) {
    if (tag == skip) return true;
  }
  return false;
}

bool HtmlArticleExtractor::isRawSkipTag(const std::string& tag) { return tag == "script" || tag == "style"; }

bool HtmlArticleExtractor::isBreakTag(const std::string& tag) {
  for (const char* br : kBreakTags) {
    if (tag == br) return true;
  }
  return false;
}

void HtmlArticleExtractor::appendBreak() {
  pendingSpace_ = false;
  while (!text_.empty() && text_.back() == ' ') text_.pop_back();
  if (!text_.empty() && text_.back() != '\n') text_.push_back('\n');
}

void HtmlArticleExtractor::handleTextChar(const char c) {
  if (!skipStack_.empty()) return;
  if (!selected_ && !fallbackInParagraph_) return;
  if (isAsciiSpace(c)) {
    if (!text_.empty()) pendingSpace_ = true;
    return;
  }
  if (pendingSpace_ && !text_.empty() && text_.back() != '\n') text_.push_back(' ');
  pendingSpace_ = false;
  text_.push_back(c);
  if (text_.size() >= maxBytes_) limitReached_ = true;
}

void HtmlArticleExtractor::handleStartTag(const std::string& tag) {
  if (isRawSkipTag(tag)) {
    rawClose_ = "</" + tag;
    rawMatch_ = 0;
    state_ = State::RawSkip;
    return;
  }
  if (!skipStack_.empty()) {
    if (isSkipTag(tag)) skipStack_.push_back(tag);
    return;
  }
  if (isSkipTag(tag)) {
    skipStack_.push_back(tag);
    return;
  }
  if (!selected_) {
    if (tag == "main" || tag == "article") {
      selected_ = true;
      regionTag_ = tag;
      regionDepth_ = 1;
      text_.clear();
      pendingSpace_ = false;
      fallbackInParagraph_ = false;
      limitReached_ = false;
      return;
    }
    if (tag == "p") {
      fallbackInParagraph_ = true;
      return;
    }
    if (tag == "br" && fallbackInParagraph_) {
      appendBreak();
      return;
    }
    return;
  }
  if (tag == regionTag_) {
    ++regionDepth_;
  } else if (tag == "br") {
    appendBreak();
  }
}

void HtmlArticleExtractor::handleEndTag(const std::string& tag) {
  if (!skipStack_.empty()) {
    if (skipStack_.back() == tag) skipStack_.pop_back();
    return;
  }
  if (selected_) {
    if (tag == regionTag_) {
      if (regionDepth_ > 0) --regionDepth_;
      if (regionDepth_ == 0) {
        appendBreak();
        done_ = true;
      }
      return;
    }
    if (isBreakTag(tag)) appendBreak();
    return;
  }
  if (tag == "p") {
    appendBreak();
    fallbackInParagraph_ = false;
  }
}

void HtmlArticleExtractor::feed(const char* data, size_t len) {
  if (!data || done_) return;
  for (size_t i = 0; i < len && !done_; ++i) {
    const char c = data[i];
    switch (state_) {
      case State::Text:
        if (c == '<') {
          state_ = State::TagStart;
          closingTag_ = false;
          tag_.clear();
        } else {
          handleTextChar(c);
        }
        break;

      case State::TagStart:
        if (c == '!') {
          declaration_ = "!";
          state_ = State::Declaration;
        } else if (c == '?') {
          declaration_ = "?";
          state_ = State::Declaration;
        } else if (c == '/') {
          closingTag_ = true;
          state_ = State::TagName;
        } else if (std::isalpha(static_cast<unsigned char>(c))) {
          tag_.clear();
          tag_.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
          state_ = State::TagName;
        } else {
          // A bare '<' in text, not a tag.
          handleTextChar('<');
          handleTextChar(c);
          state_ = State::Text;
        }
        break;

      case State::TagName:
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == ':' || c == '_') {
          if (tag_.size() < 32) tag_.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        } else if (c == '>') {
          if (closingTag_)
            handleEndTag(tag_);
          else
            handleStartTag(tag_);
          processTag();
          if (state_ != State::RawSkip) state_ = State::Text;
        } else {
          state_ = State::TagRest;
        }
        break;

      case State::TagRest:
        if (c == '>') {
          if (closingTag_)
            handleEndTag(tag_);
          else
            handleStartTag(tag_);
          processTag();
          if (state_ != State::RawSkip) state_ = State::Text;
        }
        break;

      case State::Declaration:
        if (declaration_.size() < 4) {
          declaration_.push_back(c);
          if (declaration_ == "!--") {
            state_ = State::Comment;
            commentDashes_ = 0;
          } else if (c == '>') {
            state_ = State::Text;
          }
        } else if (c == '>') {
          state_ = State::Text;
        }
        break;

      case State::Comment:
        if (c == '-') {
          if (commentDashes_ < 2) ++commentDashes_;
        } else if (c == '>' && commentDashes_ >= 2) {
          state_ = State::Text;
          commentDashes_ = 0;
        } else {
          commentDashes_ = 0;
        }
        break;

      case State::RawSkip:
        if (!rawClose_.empty()) {
          if (rawMatch_ < rawClose_.size() &&
              static_cast<char>(std::tolower(static_cast<unsigned char>(c))) == rawClose_[rawMatch_]) {
            ++rawMatch_;
          } else {
            rawMatch_ = 0;
          }
          if (rawMatch_ == rawClose_.size()) {
            // Consume the rest of the closing tag, then resume normal parsing.
            state_ = State::Text;
            closingTag_ = true;
            tag_.clear();
            rawMatch_ = 0;
            state_ = State::TagRest;
          }
        }
        break;
    }
  }
}

std::string HtmlArticleExtractor::finish() {
  if (text_.empty()) return {};
  std::string out = htmlToPlainText(text_, '\0');
  normalizeDecodedText(out);
  trimUtf8Tail(out, maxBytes_);
  trimInPlace(out);
  return out;
}
