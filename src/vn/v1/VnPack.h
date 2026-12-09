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
};

class Pack {
 public:
  using RowCallback = std::function<void(int y, const uint8_t* row, uint16_t w)>;

  bool open(Source& src, std::string* err);

  const char* str(uint32_t id) const {
    return id < strings_.size() ? strings_[id].c_str() : "";
  }
  size_t stringCount() const { return strings_.size(); }
  const std::vector<Insn>& code() const { return code_; }
  const std::vector<Choice>& choices() const { return choices_; }
  const std::vector<Asset>& assets() const { return assets_; }
  uint16_t screenW() const { return screenW_; }
  uint16_t screenH() const { return screenH_; }
  uint16_t bandY() const { return bandY_; }
  uint16_t bandH() const { return bandH_; }

  bool decodeAssetInto(size_t index, uint8_t* dst, size_t dstCapacity, std::string* err) const;
  // Streams one plane row-by-row with zero full-frame heap allocation.
  bool decodeAssetRows(size_t index, const RowCallback& onRow, std::string* err,
                       int plane = 0) const;
  // Streams X3 absolute grayscale LSB (planeAbs=1) or MSB (planeAbs=2) rows.
  bool decodeAssetRowsAbsolute(size_t index, int planeAbs, const RowCallback& onRow,
                               std::string* err) const;

  size_t lastTailExcess() const { return tailExcess_; }
  static uint64_t fnv1a(const uint8_t* data, size_t len);

 private:
  Source* src_ = nullptr;
  std::vector<std::string> strings_;
  std::vector<Insn> code_;
  std::vector<Choice> choices_;
  std::vector<Asset> assets_;
  uint16_t screenW_ = 0, screenH_ = 0, bandY_ = 0, bandH_ = 0;
  mutable size_t tailExcess_ = 0;
};

bool unpackBits(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstLen, size_t* written);

}  // namespace vnp
