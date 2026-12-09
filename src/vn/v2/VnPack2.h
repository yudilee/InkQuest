// VnPack2.h - reader for .vnpack version 2 (ChoiceScript packs).
//
// Design constraints come from the device: 380 KB RAM total, so nothing large is
// held in memory. Instructions are fetched through a small cache, strings are read
// on demand from an offset table on disk (66.685 strings in the POMA pack would
// need 267 KB of offsets alone), and expressions are evaluated by streaming the
// RPN blob. Every offset coming from the file is bounds-checked before use.
#pragma once

#include <cstdint>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace vnp2 {

constexpr uint32_t kNoExpr = 0xFFFFFFFFu;
constexpr uint32_t kNoStr = 0xFFFFFFFFu;

enum Op : uint8_t {
  kSay = 1, kPageBreak, kLineBreak, kChoice, kGoto, kGotoScene, kGosub,
  kGosubScene, kReturn, kSet, kIf, kElse, kRand, kEnd, kInputText,
  kInputNumber, kStatChart, kUnsupported, kTempInit, kFinish, kAbort,
  kSetDyn, kRandDyn, kGotoDyn, kGosubDyn, kGotoSceneDyn,
  kPushArg, kParams,  // 27, 28: argumen *gosub_scene dan nama parameter
  kGosubSceneDyn,     // 29
  kArrayDecl,         // 30: *temp_array base count default
  kMeta,              // 31: *title / *author (imm = "judul\x1fpenulis")
  kImage,             // 32: *image (a = imgIndex, imm = altOrName, imm2 = align)
};

// RPN opcodes (must match vnpk2.py).
enum Rpn : uint8_t {
  kPushNum = 1, kPushStr, kPushVar, kPushBool, kRpnOp, kRpnFunc, kPushDynGet,
  kRpnEnd = 0,
};

enum RpnOp : uint8_t {
  kOpAdd, kOpSub, kOpMul, kOpDiv, kOpPow, kOpConcat, kOpCharAt, kOpFairAdd,
  kOpFairSub, kOpEq, kOpNe, kOpLt, kOpGt, kOpLe, kOpGe, kOpAnd, kOpOr, kOpModulo,
};

enum RpnFunc : uint8_t { kFnNot, kFnRound, kFnLength, kFnLog };

// Byte source. Device: HalFile wrapper. Host: stdio.
class Source {
 public:
  virtual ~Source() = default;
  virtual uint64_t size() const = 0;
  virtual bool readAt(uint64_t off, void* dst, uint32_t len) = 0;
};

struct Insn {
  uint8_t op = 0, flags = 0;
  uint32_t a = 0, imm = 0, imm2 = 0;
};

struct Opt {
  uint32_t text = 0, cond = kNoExpr;
  uint8_t flags = 0;
  uint32_t target = 0;
};

enum OptFlags : uint8_t { kHideReuse = 1, kDisableReuse = 2, kHasCond = 4 };

struct Label {
  uint32_t name = 0, pc = 0;
};

struct Scene {
  uint32_t name = 0, entry = 0;
  uint32_t labelOff = 0;
  uint16_t labelCount = 0;
};

struct ImageEntry {
  uint32_t nameStr = 0;
  uint16_t w = 0, h = 0;
  uint8_t format = 0;  // 0 = raw 1-bit MSB-first, 1 = PackBits
  uint8_t align = 0;   // 0 = center, 1 = left, 2 = right
  uint32_t dataOff = 0, dataLen = 0;
};

// One runtime value. ChoiceScript keeps numeric literals as text and parses them
// on use, so strings stay strings; numbers appear only as results.
// Stored as a compact tagged union (<= 16 B on 32-bit ESP32-C3) so 1,755+
// variables fit comfortably in internal heap without embedding a std::string.
struct Value {
  enum Kind : uint8_t { kNum, kStr, kBool };
  union {
    double num;
    struct {
      char* ptr;
      uint32_t len;
    } s;
  };
  Kind kind = kNum;
  bool boolean = false;

  Value() noexcept : num(0.0), kind(kNum), boolean(false) {}
  ~Value() { resetStr(); }

  Value(const Value& o) : num(0.0), kind(o.kind), boolean(o.boolean) {
    if (kind == kStr) {
      if (o.s.ptr && o.s.len) {
        s.ptr = static_cast<char*>(std::malloc(size_t(o.s.len) + 1));
        if (s.ptr) {
          std::memcpy(s.ptr, o.s.ptr, o.s.len);
          s.ptr[o.s.len] = '\0';
          s.len = o.s.len;
        } else {
          s.len = 0;
        }
      } else {
        s.ptr = nullptr;
        s.len = 0;
      }
    } else {
      num = o.num;
    }
  }

  Value(Value&& o) noexcept : num(0.0), kind(o.kind), boolean(o.boolean) {
    if (kind == kStr) {
      s = o.s;
      o.s.ptr = nullptr;
      o.s.len = 0;
    } else {
      num = o.num;
    }
  }

  Value& operator=(const Value& o) {
    if (this == &o) return *this;
    Value tmp(o);
    *this = std::move(tmp);
    return *this;
  }

  Value& operator=(Value&& o) noexcept {
    if (this == &o) return *this;
    resetStr();
    kind = o.kind;
    boolean = o.boolean;
    if (kind == kStr) {
      s = o.s;
      o.s.ptr = nullptr;
      o.s.len = 0;
    } else {
      num = o.num;
    }
    return *this;
  }

  static Value Num(double v) {
    Value x;
    x.kind = kNum;
    x.num = v;
    return x;
  }
  static Value Bool(bool v) {
    Value x;
    x.kind = kBool;
    x.boolean = v;
    return x;
  }
  static Value Str(const char* data, size_t len) {
    Value x;
    x.kind = kStr;
    x.s.ptr = nullptr;
    x.s.len = 0;
    if (data && len) {
      char* buf = static_cast<char*>(std::malloc(len + 1));
      if (buf) {
        std::memcpy(buf, data, len);
        buf[len] = '\0';
        x.s.ptr = buf;
        x.s.len = uint32_t(len);
      }
    }
    return x;
  }
  static Value Str(const std::string& str) { return Str(str.data(), str.size()); }

  const char* cStr() const { return (kind == kStr && s.ptr) ? s.ptr : ""; }
  uint32_t strLen() const { return kind == kStr ? s.len : 0; }
  bool strEmpty() const { return kind != kStr || s.len == 0; }
  std::string strCopy() const { return (kind == kStr && s.ptr && s.len) ? std::string(s.ptr, s.len) : std::string(); }
  bool strEquals(const char* lit) const { return std::strcmp(cStr(), lit) == 0; }
  bool strEquals(const Value& o) const {
    return strLen() == o.strLen() && std::memcmp(cStr(), o.cStr(), strLen()) == 0;
  }

 private:
  void resetStr() noexcept {
    if (kind == kStr && s.ptr) {
      std::free(s.ptr);
      s.ptr = nullptr;
      s.len = 0;
    }
  }
};
static_assert(sizeof(void*) != 4 || sizeof(Value) <= 16, "Value must stay <= 16B on 32-bit");

class VarStore {
 public:
  virtual ~VarStore() = default;
  // nullptr when the variable does not exist: the engine treats that as an error,
  // not as zero, and so must we.
  virtual Value* get(uint32_t index) = 0;
  // Dynamic names ("arr[i]"): nullptr when unknown, so the caller can fall back
  // to the plain variable table.
  virtual Value* byName(const std::string& name) { (void)name; return nullptr; }
};

class Pack2 {
 public:
  bool open(Source& src, std::string* err);

  uint32_t insnCount() const { return insnCount_; }
  // Dari instruksi pertama (*title / *author); kosong kalau pack lama.
  const std::string& title() const { return metaTitle_; }
  const std::string& author() const { return metaAuthor_; }
  uint32_t sceneCount() const { return sceneCount_; }
  uint32_t varCount() const { return varCount_; }
  uint32_t stringCount() const { return strCount_; }
  uint32_t orderCount() const { return orderCount_; }
  uint32_t imageCount() const { return imgCount_; }

  bool insnAt(uint32_t pc, Insn* out);
  bool strAt(uint32_t idx, std::string* out);
  bool sceneAt(uint32_t idx, Scene* out);
  bool orderAt(uint32_t idx, uint32_t* sceneIdx);
  bool optionsAt(uint32_t start, uint32_t count, std::vector<Opt>* out);
  bool varName(uint32_t idx, std::string* out);

  using ImageRowCallback = std::function<void(int y, const uint8_t* row, uint16_t w)>;
  bool imageAt(uint32_t idx, ImageEntry* out);
  bool decodeImageRows(uint32_t idx, const ImageRowCallback& onRow, std::string* err);

  // Dynamic variable access (ChoiceScript `X[i]`, `{name}`): the name is only known
  // at run time, so the table is indexed by a hash built once on first use.
  int64_t varByName(const std::string& name);

  // Evaluate the RPN program that starts at `off` bytes into the expression blob.
  // The blob is read in small windows so an expression costs one 256-byte read.
  bool evalExpr(uint32_t off, VarStore& vars, Value* out, std::string* err);

  // Text of a SAY instruction with ${...} values substituted. `interpOff` points
  // into the expression blob at a table of u32 expression offsets.
  bool renderSay(uint32_t strIdx, uint32_t interpOff, uint32_t interpCount,
                 VarStore& vars, std::string* out, std::string* err);

  // Label pc inside a scene, or -1.
  int64_t labelPc(uint32_t sceneIdx, const std::string& name, std::string* err);

  // Dipakai evaluator RPN internal; publik supaya tetap bisa diuji langsung.
  bool exprByte(uint32_t off, uint8_t* b);
  bool exprU32(uint32_t off, uint32_t* v);

  uint32_t insnCacheHits() const { return cacheHits_; }
  uint32_t insnReads() const { return cacheMisses_; }

 private:
  bool readHeader(std::string* err);
  bool readU32(uint64_t off, uint32_t* v);

  Source* src_ = nullptr;
  uint32_t version_ = 0;
  std::string metaTitle_, metaAuthor_;
  uint32_t insnCount_ = 0, insnOff_ = 0;
  uint32_t exprCount_ = 0, exprOff_ = 0;
  uint32_t strCount_ = 0, strOff_ = 0;
  uint32_t strDataLen_ = 0, strDataOff_ = 0;
  uint32_t sceneCount_ = 0, sceneOff_ = 0;
  uint32_t varCount_ = 0, varOff_ = 0;
  uint32_t orderCount_ = 0, orderOff_ = 0;
  uint32_t startScene_ = 0;
  uint32_t imgCount_ = 0, imgTableOff_ = 0;

  // instruction cache: 64 instructions = 1 KB
  static constexpr uint32_t kInsnCache = 64;
  Insn cache_[kInsnCache];
  uint32_t cacheBase_ = 0xFFFFFFFFu;
  uint32_t cacheHits_ = 0, cacheMisses_ = 0;

  // name hash table, built on first dynamic lookup (6 bytes per variable)
  struct __attribute__((packed)) NameHashEntry {
    uint32_t hash = 0;
    uint16_t index = 0;
  };
  static_assert(sizeof(NameHashEntry) == 6, "NameHashEntry must remain 6B packed");
  std::vector<NameHashEntry> nameHash_;
  bool nameIndexBuilt_ = false;

  // 8-entry LRU cache for label lookups
  struct LabelCacheEntry {
    uint32_t sceneIdx = 0xFFFFFFFFu;
    std::string name;
    int64_t pc = -1;
    uint32_t stamp = 0;
  };
  static constexpr size_t kLabelCacheSize = 8;
  LabelCacheEntry labelCache_[kLabelCacheSize];
  uint32_t labelCacheTick_ = 0;

  // expression window: 256 bytes
  static constexpr uint32_t kExprWindow = 256;
  uint8_t exprWin_[kExprWindow];
  uint32_t exprWinBase_ = 0xFFFFFFFFu;
};

bool parseNumber(const std::string& s, double* out);
std::string jsStr(const Value& v);
bool jsBool(const Value& v, bool* out, std::string* err);
double jsNum(const Value& v, bool* ok);

}  // namespace vnp2
