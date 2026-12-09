// VnPack.h - .vnpack reader for the device build (VNPACK.md, version 1).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace vnp {

constexpr char kMagic[4] = {'V', 'N', 'P', 'K'};
constexpr uint16_t kVersion = 1;
constexpr size_t kHeaderSize = 64;
constexpr size_t kAssetEntry = 32;
constexpr size_t kChoiceEntry = 16;
constexpr size_t kInsnSize = 7;

enum Op : uint8_t {
  kSay = 1, kFrame = 2, kSet = 3, kAdd = 4, kJump = 5, kJz = 6, kJnz = 7, kMenu = 8,
  kHalt = 9, kNop = 10, kJeq = 11, kJne = 12, kCall = 13, kRet = 14,
  kJlt = 15, kJge = 16, kJgt = 17, kJle = 18,
};

enum CondOp : uint8_t { kCondNone = 0, kCondEq, kCondNe, kCondLt, kCondGe, kCondGt, kCondLe };

struct Insn {
  uint8_t op;
  uint16_t a;
  uint32_t b;
};

struct Asset {
  uint32_t nameId;
  uint8_t kind;
  uint16_t w, h;
  uint8_t format;  // 0 raw, 1 PackBits, 2 2-bit grayscale (BW+LSB+MSB PackBits planes)
  uint32_t off, len, maskOff, maskLen;
};

struct Choice {
  uint32_t text;
  uint16_t varId;
  uint8_t op;
  int16_t val;
  uint32_t target;
};

class Source {
 public:
  virtual ~Source() = default;
  virtual uint64_t size() const = 0;
  virtual bool readAt(uint64_t off, void* dst, uint32_t len) = 0;
  virtual void setDataSplit(uint64_t /*splitOff*/) {}
};

class Pack {
 public:
  using RowCallback = std::function<void(int y, const uint8_t* row, uint16_t w)>;

  struct ChapterEntry {
    std::string name;
    uint32_t pc = 0;
  };

  bool open(Source& src, std::string* err);

  std::string readString(uint32_t id) const;
  bool readInsn(uint32_t pc, Insn& out) const;
  bool readChoice(uint32_t index, Choice& out) const;
  bool readAsset(size_t index, Asset& out) const;

  size_t stringCount() const { return strCount_; }
  size_t codeCount() const { return codeCount_; }
  size_t choiceCount() const { return choiceCount_; }
  size_t assetCount() const { return assetCount_; }
  uint32_t maxVarCount() const { return maxVarCount_; }
  uint16_t screenW() const { return screenW_; }
  uint16_t screenH() const { return screenH_; }
  uint16_t bandY() const { return bandY_; }
  uint16_t bandH() const { return bandH_; }
  const std::string& title() const { return title_; }
  int32_t titleAsset() const { return titleAsset_; }
  const std::vector<ChapterEntry>& chapters() const { return chapters_; }

  bool decodeAssetInto(size_t index, uint8_t* dst, size_t dstCapacity, std::string* err) const;
  // Streams one plane row-by-row with zero full-frame heap allocation.
  bool decodeAssetRows(size_t index, const RowCallback& onRow, std::string* err,
                       int plane = 0) const;
  // Streams X3 absolute grayscale LSB (planeAbs=1) or MSB (planeAbs=2) rows.
  bool decodeAssetRowsAbsolute(size_t index, int planeAbs, const RowCallback& onRow,
                               std::string* err) const;
  bool readPlane0Blob(size_t index, std::vector<uint8_t>& out, size_t maxBytes = 49152) const;
  bool decodePackBitsRows(const uint8_t* src, size_t srcLen, uint16_t w, uint16_t h,
                          const RowCallback& onRow, std::string* err) const;

  size_t lastTailExcess() const { return tailExcess_; }
  static uint64_t fnv1a(const uint8_t* data, size_t len);

 private:
  Source* src_ = nullptr;
  uint64_t fileSize_ = 0;
  uint32_t strOff_ = 0, strLen_ = 0, strCount_ = 0;
  uint64_t strDataStart_ = 0;
  uint32_t codeOff_ = 0, codeCount_ = 0;
  uint32_t choiceOff_ = 0, choiceCount_ = 0;
  uint32_t assetOff_ = 0, assetCount_ = 0;
  uint32_t maxVarCount_ = 16;
  mutable uint32_t insnCacheStart_ = 0xFFFFFFFFu;
  mutable uint32_t insnCacheCount_ = 0;
  mutable uint8_t insnCache_[252]{};
  mutable int32_t cachedAssetIdx_ = -1;
  mutable Asset cachedAsset_{};
  uint16_t screenW_ = 0, screenH_ = 0, bandY_ = 0, bandH_ = 0;
  std::string title_;
  int32_t titleAsset_ = -1;
  std::vector<ChapterEntry> chapters_;
  mutable size_t tailExcess_ = 0;
};

bool unpackBits(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstLen, size_t* written);

}  // namespace vnp
