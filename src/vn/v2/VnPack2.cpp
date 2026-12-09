// VnPack2.cpp - see VnPack2.h for the layout and the RAM reasoning.
#include "VnPack2.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace vnp2 {
namespace {

constexpr size_t kHeaderSize = 72;
constexpr size_t kInsnSize = 16;
constexpr size_t kOptSize = 16;
constexpr size_t kVarSize = 12;
constexpr size_t kSceneSize = 16;
constexpr size_t kLabelSize = 12;
constexpr size_t kImageEntrySize = 20;
constexpr uint32_t kNoIndex = 0xFFFFFFFFu;

uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

std::string fmtDouble(double v) {
  if (std::isnan(v)) return "NaN";
  if (std::isinf(v)) return v < 0 ? "-Infinity" : "Infinity";
  if (v == 0) return "0";
  if (v == std::floor(v) && std::fabs(v) < 1e21) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.0f", v);
    return buf;
  }
  // 17 significant digits round-trips; trim what JavaScript would not print.
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  std::string s(buf);
  // %.17g can leave 0.30000000000000004-style noise; shorten progressively while
  // the value still parses back exactly.
  for (int prec = 1; prec <= 17; ++prec) {
    char t[40];
    std::snprintf(t, sizeof(t), "%.*g", prec, v);
    if (std::strtod(t, nullptr) == v) { s = t; break; }
  }
  return s;
}

}  // namespace

bool parseNumber(const std::string& s, double* out) {
  if (s.empty()) return false;
  char* end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  if (end == s.c_str() || *end != '\0') {
    // strtod accepts leading spaces and "inf"; ChoiceScript does not.
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    if (i != 0) return parseNumber(s.substr(i), out);
    return false;
  }
  *out = v;
  return true;
}

std::string jsStr(const Value& v) {
  switch (v.kind) {
    case Value::kBool: return v.boolean ? "true" : "false";
    case Value::kNum: return fmtDouble(v.num);
    default: return v.strCopy();
  }
}

// ChoiceScript truthiness is loose: 0 and "" are false, any non-zero number or
// other non-empty string is true. Strict JS-boolean rules break corpus conditions
// like `*if attendance` right after `*set attendance 0`.
bool jsBool(const Value& v, bool* out, std::string* err) {
  (void)err;
  switch (v.kind) {
    case Value::kBool: *out = v.boolean; return true;
    case Value::kNum: *out = v.num != 0; return true;
    case Value::kStr: {
      if (v.strEquals("true")) { *out = true; return true; }
      if (v.strEmpty() || v.strEquals("false")) { *out = false; return true; }
      double d = 0;
      if (parseNumber(v.cStr(), &d)) { *out = d != 0; return true; }
      *out = true;  // non-empty text counts as true
      return true;
    }
    default: *out = false; return true;
  }
}

double jsNum(const Value& v, bool* ok) {
  if (v.kind == Value::kNum) { *ok = true; return v.num; }
  if (v.kind == Value::kStr) {
    double d = 0;
    if (parseNumber(v.cStr(), &d)) { *ok = true; return d; }
  }
  *ok = false;
  return 0;
}

bool Pack2::readU32(uint64_t off, uint32_t* v) {
  uint8_t b[4];
  if (!src_->readAt(off, b, 4)) return false;
  *v = rd32(b);
  return true;
}

bool Pack2::open(Source& src, std::string* err) {
  src_ = &src;
  if (src.size() < kHeaderSize) { if (err) *err = "pack too short"; return false; }
  uint8_t h[kHeaderSize];
  if (!src.readAt(0, h, kHeaderSize)) { if (err) *err = "header unreadable"; return false; }
  if (std::memcmp(h, "VNPK", 4) != 0) { if (err) *err = "bad magic"; return false; }
  version_ = rd16(h + 4);
  if (version_ != 2) { if (err) *err = "wrong version " + std::to_string(version_); return false; }
  insnCount_ = rd32(h + 8);  insnOff_ = rd32(h + 12);
  exprCount_ = rd32(h + 16); exprOff_ = rd32(h + 20);
  strCount_ = rd32(h + 24);  strOff_ = rd32(h + 28);
  strDataLen_ = rd32(h + 32); strDataOff_ = rd32(h + 36);
  sceneCount_ = rd32(h + 40); sceneOff_ = rd32(h + 44);
  varCount_ = rd32(h + 48);  varOff_ = rd32(h + 52);
  orderCount_ = rd32(h + 56); orderOff_ = rd32(h + 60);
  startScene_ = rd32(h + 64);
  const uint32_t imgHdrOff = rd32(h + 68);
  imgCount_ = 0;
  imgTableOff_ = 0;
  (void)exprCount_;

  const uint64_t size = src.size();
  struct Range { const char* name; uint64_t off, len; };
  const Range ranges[] = {
      {"insn", insnOff_, uint64_t(insnCount_) * kInsnSize},
      {"str", strOff_, uint64_t(strCount_ + 1) * 4},
      {"strdata", strDataOff_, strDataLen_},
      {"scene", sceneOff_, uint64_t(sceneCount_) * kSceneSize},
      {"var", varOff_, uint64_t(varCount_) * kVarSize},
      {"order", orderOff_, uint64_t(orderCount_) * 4},
  };
  for (const auto& r : ranges) {
    if (r.len && (r.off < kHeaderSize || r.off + r.len > size)) {
      if (err) *err = std::string("section ") + r.name + " outside file";
      return false;
    }
  }
  if (exprOff_ < kHeaderSize || exprOff_ > strOff_) { if (err) *err = "expression blob outside file"; return false; }

  if (imgHdrOff != 0) {
    if (imgHdrOff < kHeaderSize || uint64_t(imgHdrOff) + 4 > size) {
      if (err) *err = "image header outside file";
      return false;
    }
    if (!readU32(imgHdrOff, &imgCount_)) {
      if (err) *err = "image count unreadable";
      return false;
    }
    if (uint64_t(imgHdrOff) + 4 + uint64_t(imgCount_) * kImageEntrySize > size) {
      if (err) *err = "image table outside file";
      return false;
    }
    imgTableOff_ = imgHdrOff + 4;
  }

  // Metadata cerita dibaca sekali dari instruksi pertama, supaya layar awal
  // bisa menampilkan judul/penulis tanpa menjalankan VM.
  if (insnCount_ > 0) {
    Insn first;
    if (insnAt(0, &first) && first.op == kMeta) {
      std::string meta;
      if (strAt(first.imm, &meta)) {
        const size_t cut = meta.find('\x1f');
        if (cut == std::string::npos) {
          metaTitle_ = meta;
        } else {
          metaTitle_ = meta.substr(0, cut);
          metaAuthor_ = meta.substr(cut + 1);
        }
      }
    }
  }
  return true;

}

bool Pack2::insnAt(uint32_t pc, Insn* out) {
  if (pc >= insnCount_) return false;
  if (cacheBase_ == kNoIndex || pc < cacheBase_ || pc >= cacheBase_ + kInsnCache) {
    const uint32_t remaining = insnCount_ - pc;
    const uint32_t n = remaining < kInsnCache ? remaining : kInsnCache;
    uint8_t buf[kInsnCache * kInsnSize];
    if (!src_->readAt(uint64_t(insnOff_) + uint64_t(pc) * kInsnSize, buf, n * kInsnSize)) return false;
    for (uint32_t i = 0; i < n; ++i) {
      const uint8_t* p = buf + i * kInsnSize;
      cache_[i].op = p[0];
      cache_[i].flags = p[1];
      cache_[i].a = rd32(p + 4);
      cache_[i].imm = rd32(p + 8);
      cache_[i].imm2 = rd32(p + 12);
    }
    cacheBase_ = pc;
    ++cacheMisses_;
  } else {
    ++cacheHits_;
  }
  *out = cache_[pc - cacheBase_];
  return true;
}

bool Pack2::strAt(uint32_t idx, std::string* out) {
  if (idx >= strCount_) return false;
  uint8_t b[8];
  if (!src_->readAt(uint64_t(strOff_) + uint64_t(idx) * 4, b, 8)) return false;
  const uint32_t a = rd32(b), c = rd32(b + 4);
  if (c < a || c > strDataLen_) return false;
  out->resize(c - a);
  if (c == a) return true;
  return src_->readAt(uint64_t(strDataOff_) + a, out->data(), c - a);
}

bool Pack2::sceneAt(uint32_t idx, Scene* out) {
  if (idx >= sceneCount_) return false;
  uint8_t b[kSceneSize];
  if (!src_->readAt(uint64_t(sceneOff_) + uint64_t(idx) * kSceneSize, b, kSceneSize)) return false;
  out->name = rd32(b);
  out->entry = rd32(b + 4);
  out->labelCount = rd16(b + 8);
  out->labelOff = rd32(b + 12);
  return true;
}

bool Pack2::orderAt(uint32_t idx, uint32_t* sceneIdx) {
  if (idx >= orderCount_) return false;
  return readU32(uint64_t(orderOff_) + uint64_t(idx) * 4, sceneIdx);
}

bool Pack2::imageAt(uint32_t idx, ImageEntry* out) {
  if (!out || idx >= imgCount_ || imgTableOff_ == 0) return false;
  uint8_t b[kImageEntrySize];
  if (!src_->readAt(uint64_t(imgTableOff_) + uint64_t(idx) * kImageEntrySize, b, kImageEntrySize)) {
    return false;
  }
  out->nameStr = rd32(b);
  out->w = rd16(b + 4);
  out->h = rd16(b + 6);
  out->format = b[8];
  out->align = b[9];
  out->dataOff = rd32(b + 12);
  out->dataLen = rd32(b + 16);
  return true;
}

bool Pack2::decodeImageRows(uint32_t idx, const ImageRowCallback& onRow, std::string* err) {
  ImageEntry im;
  if (!imageAt(idx, &im)) {
    if (err) *err = "image index out of range";
    return false;
  }
  const size_t rowBytes = static_cast<size_t>((im.w + 7) / 8);
  if (im.w == 0 || im.w > 512 || im.h == 0 || rowBytes > 64) {
    if (err) *err = "invalid v2 image geometry";
    return false;
  }
  if (uint64_t(im.dataOff) + im.dataLen > src_->size()) {
    if (err) *err = "v2 image data out of bounds";
    return false;
  }

  uint8_t rowBuf[64];
  const size_t need = rowBytes * im.h;
  if (im.format == 0) {
    if (im.dataLen < need) {
      if (err) *err = "raw v2 image truncated";
      return false;
    }
    for (uint16_t y = 0; y < im.h; ++y) {
      if (!src_->readAt(uint64_t(im.dataOff) + uint64_t(y) * rowBytes, rowBuf, uint32_t(rowBytes))) {
        if (err) *err = "cannot read v2 image row";
        return false;
      }
      if (onRow) onRow(y, rowBuf, im.w);
    }
    return true;
  }
  if (im.format != 1) {
    if (err) *err = "unknown v2 image format";
    return false;
  }

  uint8_t chunk[256];
  uint32_t readPos = 0, chunkPos = 0, chunkAvail = 0;
  auto getByte = [&](uint8_t& out) -> bool {
    if (chunkPos >= chunkAvail) {
      if (readPos >= im.dataLen) return false;
      const uint32_t n = std::min<uint32_t>(sizeof(chunk), im.dataLen - readPos);
      if (!src_->readAt(uint64_t(im.dataOff) + readPos, chunk, n)) return false;
      readPos += n;
      chunkPos = 0;
      chunkAvail = n;
    }
    out = chunk[chunkPos++];
    return true;
  };

  size_t o = 0, rowFill = 0;
  int curY = 0;
  auto pushBytes = [&](const uint8_t* data, size_t n, uint8_t fillVal, bool isRepeat) {
    size_t done = 0;
    while (done < n) {
      const size_t take = std::min(n - done, rowBytes - rowFill);
      if (isRepeat) std::memset(rowBuf + rowFill, fillVal, take);
      else std::memcpy(rowBuf + rowFill, data + done, take);
      rowFill += take;
      done += take;
      if (rowFill == rowBytes) {
        if (onRow) onRow(curY, rowBuf, im.w);
        ++curY;
        rowFill = 0;
      }
    }
  };

  while (o < need) {
    uint8_t ctrl = 0;
    if (!getByte(ctrl)) {
      if (err) *err = "v2 PackBits image ends early";
      return false;
    }
    if (ctrl < 128) {
      const size_t count = static_cast<size_t>(ctrl) + 1;
      const size_t wanted = std::min(count, need - o);
      size_t done = 0;
      while (done < wanted) {
        if (chunkPos >= chunkAvail) {
          uint8_t b = 0;
          if (!getByte(b)) {
            if (err) *err = "v2 PackBits literal truncated";
            return false;
          }
          pushBytes(&b, 1, 0, false);
          ++done;
        } else {
          const size_t take = std::min<size_t>(wanted - done, chunkAvail - chunkPos);
          pushBytes(chunk + chunkPos, take, 0, false);
          chunkPos += take;
          done += take;
        }
      }
      o += wanted;
    } else if (ctrl > 128) {
      const size_t count = 257 - static_cast<size_t>(ctrl);
      uint8_t v = 0;
      if (!getByte(v)) {
        if (err) *err = "v2 PackBits repeat missing";
        return false;
      }
      const size_t wanted = std::min(count, need - o);
      pushBytes(nullptr, wanted, v, true);
      o += wanted;
    }
  }
  return true;
}

bool Pack2::optionsAt(uint32_t start, uint32_t count, std::vector<Opt>* out) {
  const uint64_t base = uint64_t(insnOff_) + uint64_t(insnCount_) * kInsnSize;
  const uint64_t total = (exprOff_ - base) / kOptSize;
  if (uint64_t(start) + count > total) return false;
  out->resize(count);
  uint8_t b[kOptSize];
  for (uint32_t i = 0; i < count; ++i) {
    if (!src_->readAt(base + uint64_t(start + i) * kOptSize, b, kOptSize)) return false;
    (*out)[i].text = rd32(b);
    (*out)[i].cond = rd32(b + 4);
    (*out)[i].flags = b[8];
    (*out)[i].target = rd32(b + 12);
  }
  return true;
}

namespace {
uint32_t nameHash(const std::string& s) {
  uint32_t h = 2166136261u;
  for (unsigned char c : s) {
    h ^= c;
    h *= 16777619u;
  }
  return h;
}
}  // namespace

int64_t Pack2::varByName(const std::string& name) {
  if (!nameIndexBuilt_) {
    nameHash_.reserve(varCount_);
    for (uint32_t i = 0; i < varCount_ && i <= 0xFFFFu; ++i) {
      std::string n;
      if (!varName(i, &n)) continue;
      nameHash_.push_back(NameHashEntry{nameHash(n), uint16_t(i)});
    }
    std::sort(nameHash_.begin(), nameHash_.end(),
              [](const NameHashEntry& a, const NameHashEntry& b) {
                return a.hash != b.hash ? a.hash < b.hash : a.index < b.index;
              });
    nameIndexBuilt_ = true;
  }
  const uint32_t h = nameHash(name);
  auto it = std::lower_bound(nameHash_.begin(), nameHash_.end(), h,
                             [](const NameHashEntry& e, uint32_t target) { return e.hash < target; });
  std::string n;
  for (; it != nameHash_.end() && it->hash == h; ++it) {
    const uint32_t idx = it->index;
    if (varName(idx, &n) && n == name) return int64_t(idx);
  }
  return -1;
}

bool Pack2::varName(uint32_t idx, std::string* out) {
  if (idx >= varCount_) return false;
  uint8_t b[kVarSize];
  if (!src_->readAt(uint64_t(varOff_) + uint64_t(idx) * kVarSize, b, kVarSize)) return false;
  return strAt(rd32(b), out);
}

bool Pack2::exprByte(uint32_t off, uint8_t* b) {
  const uint32_t abs = exprOff_ + off;
  if (exprWinBase_ == kNoIndex || abs < exprWinBase_ || abs >= exprWinBase_ + kExprWindow) {
    // Do not read past the string offset table into the previous blob.
    const uint32_t remaining = (strOff_ > abs) ? (strOff_ - abs) : 0;
    const uint32_t n = remaining < kExprWindow ? remaining : kExprWindow;
    if (n == 0) return false;
    if (!src_->readAt(abs, exprWin_, n)) return false;
    exprWinBase_ = abs;
  }
  *b = exprWin_[abs - exprWinBase_];
  return true;
}

bool Pack2::exprU32(uint32_t off, uint32_t* v) {
  uint8_t b[4];
  for (int i = 0; i < 4; ++i) if (!exprByte(off + i, &b[i])) return false;
  *v = rd32(b);
  return true;
}

namespace {
struct EvalCtx {
  Pack2* pack;
  VarStore* vars;
  uint32_t pos;
  std::string* err;
  int depth;
};

bool evalProgram(EvalCtx& c, Value* out) {
  if (++c.depth > 64) { *c.err = "expression nested too deep"; return false; }
  std::vector<Value> stack;
  stack.reserve(8);
  for (;;) {
    uint8_t op = 0;
    if (!c.pack->exprByte(c.pos++, &op)) { *c.err = "expression out of range"; return false; }
    if (op == kRpnEnd) break;
    switch (op) {
      case kPushNum:
      case kPushStr:
      case kPushVar: {
        uint32_t v = 0;
        if (!c.pack->exprU32(c.pos, &v)) { *c.err = "expression truncated"; return false; }
        c.pos += 4;
        if (op == kPushVar) {
          Value* p = c.vars->get(v);
          if (!p) {
            std::string name;
            c.pack->varName(v, &name);
            *c.err = "Non-existent variable '" + name + "'";
            return false;
          }
          stack.push_back(*p);
        } else if (op == kPushStr) {
          std::string s;
          if (!c.pack->strAt(v, &s)) { *c.err = "string index out of range"; return false; }
          stack.push_back(Value::Str(std::move(s)));
        } else {
          stack.push_back(Value::Num(double(int32_t(v))));
        }
        break;
      }
      case kPushDynGet: {
        if (stack.empty()) { *c.err = "expression stack underflow"; return false; }
        Value name = stack.back();
        stack.pop_back();
        const std::string nm = jsStr(name);
        const int64_t idx = c.pack->varByName(nm);
        if (idx < 0) {  // only then is it an array slot
          if (Value* dyn = c.vars->byName(nm)) {
            stack.push_back(*dyn);
            break;
          }
        }
        if (idx < 0) { *c.err = "Non-existent variable '" + nm + "'"; return false; }
        Value* p = c.vars->get(uint32_t(idx));
        if (!p) { *c.err = "Non-existent variable '" + nm + "'"; return false; }
        stack.push_back(*p);
        break;
      }
      case kPushBool: {
        uint8_t b = 0;
        if (!c.pack->exprByte(c.pos++, &b)) { *c.err = "expression truncated"; return false; }
        stack.push_back(Value::Bool(b != 0));
        break;
      }
      case kRpnOp: {
        uint8_t code = 0;
        if (!c.pack->exprByte(c.pos++, &code)) { *c.err = "expression truncated"; return false; }
        if (stack.size() < 2) { *c.err = "expression stack underflow"; return false; }
        Value b = stack.back(); stack.pop_back();
        Value a = stack.back(); stack.pop_back();
        bool ok1 = true, ok2 = true;
        switch (code) {
          case kOpAdd: stack.push_back(Value::Num(jsNum(a, &ok1) + jsNum(b, &ok2))); break;
          case kOpSub: stack.push_back(Value::Num(jsNum(a, &ok1) - jsNum(b, &ok2))); break;
          case kOpMul: stack.push_back(Value::Num(jsNum(a, &ok1) * jsNum(b, &ok2))); break;
          case kOpDiv: {
            const double d = jsNum(b, &ok2);
            if (d == 0) { *c.err = "can't divide by zero"; return false; }
            stack.push_back(Value::Num(jsNum(a, &ok1) / d));
            break;
          }
          case kOpPow: stack.push_back(Value::Num(std::pow(jsNum(a, &ok1), jsNum(b, &ok2)))); break;
          case kOpConcat: stack.push_back(Value::Str(jsStr(a) + jsStr(b))); break;
          case kOpCharAt: {
            const std::string s = jsStr(a);
            const double d = jsNum(b, &ok2);
            const int64_t i = int64_t(d);
            if (i < 1 || size_t(i) > s.size()) {
              *c.err = "There is no character at position " + fmtDouble(d);
              return false;
            }
            stack.push_back(Value::Str(std::string(1, s[size_t(i - 1)])));
            break;
          }
          case kOpFairAdd:
          case kOpFairSub: {
            const double v1 = jsNum(a, &ok1);
            double v2 = jsNum(b, &ok2);
            if (code == kOpFairSub) v2 = 0 - v2;
            if (!(v1 >= 0 && v1 <= 100)) {
              *c.err = "Can't fairAdd to non-percentile value: " + fmtDouble(v1);
              return false;
            }
            if (v2 > 0) {
              double value = std::floor(v1 + v2 * ((100 - v1) / 100));
              if (value > 99) value = 99;
              stack.push_back(Value::Num(value));
            } else {
              double value = std::ceil(v1 - (0 - v2) * (v1 / 100));
              if (value < 1) value = 1;
              stack.push_back(Value::Num(value));
            }
            break;
          }
          case kOpEq:
          case kOpNe: {
            bool eq = false;
            if (a.kind == Value::kNum && b.kind == Value::kStr) {
              double d = 0;
              eq = parseNumber(b.cStr(), &d) && d == a.num;
            } else if (b.kind == Value::kNum && a.kind == Value::kStr) {
              double d = 0;
              eq = parseNumber(a.cStr(), &d) && d == b.num;
            } else if (a.kind == b.kind) {
              eq = (a.kind == Value::kNum) ? a.num == b.num
                   : (a.kind == Value::kBool) ? a.boolean == b.boolean
                                              : a.strEquals(b);
            } else if (a.kind == Value::kBool || b.kind == Value::kBool) {
              eq = jsStr(a) == jsStr(b);
            }
            if (!eq) eq = jsStr(a) == jsStr(b);
            stack.push_back(Value::Bool(code == kOpEq ? eq : !eq));
            break;
          }
          case kOpLt: stack.push_back(Value::Bool(jsNum(a, &ok1) < jsNum(b, &ok2))); break;
          case kOpGt: stack.push_back(Value::Bool(jsNum(a, &ok1) > jsNum(b, &ok2))); break;
          case kOpLe: stack.push_back(Value::Bool(jsNum(a, &ok1) <= jsNum(b, &ok2))); break;
          case kOpGe: stack.push_back(Value::Bool(jsNum(a, &ok1) >= jsNum(b, &ok2))); break;
          case kOpAnd:
          case kOpOr: {
            bool x = false, y = false;
            if (!jsBool(a, &x, c.err) || !jsBool(b, &y, c.err)) return false;
            stack.push_back(Value::Bool(code == kOpAnd ? (x && y) : (x || y)));
            break;
          }
          case kOpModulo: {
            const double x = jsNum(a, &ok1), y = jsNum(b, &ok2);
            stack.push_back(Value::Num(y == 0 ? std::nan("") : std::fmod(x, y)));
            break;
          }
          default: *c.err = "unknown operator " + std::to_string(code); return false;
        }
        if (!ok1 || !ok2) { *c.err = "Not a number"; return false; }
        break;
      }
      case kRpnFunc: {
        uint8_t code = 0;
        if (!c.pack->exprByte(c.pos++, &code)) { *c.err = "expression truncated"; return false; }
        if (stack.empty()) { *c.err = "expression stack underflow"; return false; }
        Value a = stack.back(); stack.pop_back();
        switch (code) {
          case kFnNot: {
            bool b = false;
            if (!jsBool(a, &b, c.err)) return false;
            stack.push_back(Value::Bool(!b));
            break;
          }
          case kFnRound: {
            bool ok = true;
            stack.push_back(Value::Num(std::floor(jsNum(a, &ok) + 0.5)));
            if (!ok) { *c.err = "Not a number"; return false; }
            break;
          }
          case kFnLength: stack.push_back(Value::Num(double(jsStr(a).size()))); break;
          case kFnLog: {
            bool ok = true;
            const double v = jsNum(a, &ok);
            if (!ok) { *c.err = "Not a number"; return false; }
            stack.push_back(Value::Num(std::log10(v)));
            break;
          }
          default: *c.err = "unknown function " + std::to_string(code); return false;
        }
        break;
      }
      default: *c.err = "unknown RPN opcode " + std::to_string(op); return false;
    }
  }
  --c.depth;
  if (stack.size() != 1) { *c.err = "unbalanced expression stack"; return false; }
  *out = stack.back();
  return true;
}
}  // namespace

bool Pack2::evalExpr(uint32_t off, VarStore& vars, Value* out, std::string* err) {
  EvalCtx c{this, &vars, off, err, 0};
  return evalProgram(c, out);
}

bool Pack2::renderSay(uint32_t strIdx, uint32_t interpOff, uint32_t interpCount,
                      VarStore& vars, std::string* out, std::string* err) {
  std::string text;
  if (!strAt(strIdx, &text)) { if (err) *err = "say string out of range"; return false; }
  if (!interpCount) { *out = std::move(text); return true; }
  out->clear();
  size_t k = 0;
  for (uint32_t i = 0; i < interpCount; ++i) {
    const size_t mark = text.find('\x01', k);
    if (mark == std::string::npos) { if (err) *err = "missing interpolation marker"; return false; }
    out->append(text, k, mark - k);
    uint32_t eoff = 0;
    if (!exprU32(interpOff + i * 4, &eoff)) { if (err) *err = "interpolation table out of range"; return false; }
    Value v;
    if (!evalExpr(eoff, vars, &v, err)) return false;
    out->append(jsStr(v));
    k = mark + 1;
  }
  out->append(text, k, std::string::npos);
  return true;
}

int64_t Pack2::labelPc(uint32_t sceneIdx, const std::string& name, std::string* err) {
  for (size_t i = 0; i < kLabelCacheSize; ++i) {
    if (labelCache_[i].sceneIdx == sceneIdx && labelCache_[i].name == name) {
      labelCache_[i].stamp = ++labelCacheTick_;
      return labelCache_[i].pc;
    }
  }
  Scene sc;
  if (!sceneAt(sceneIdx, &sc)) { if (err) *err = "scene out of range"; return -1; }
  constexpr uint32_t kBatch = 16;
  uint8_t buf[kBatch * kLabelSize];
  int64_t foundPc = -1;
  for (uint32_t base = 0; base < sc.labelCount && foundPc < 0; base += kBatch) {
    const uint32_t n = std::min(kBatch, uint32_t(sc.labelCount) - base);
    if (!src_->readAt(uint64_t(sc.labelOff) + uint64_t(base) * kLabelSize, buf, n * kLabelSize)) {
      if (err) *err = "label table unreadable";
      return -1;
    }
    for (uint32_t i = 0; i < n; ++i) {
      const uint8_t* b = buf + i * kLabelSize;
      std::string nm;
      if (!strAt(rd32(b), &nm)) continue;
      if (nm == name) {
        foundPc = int64_t(rd32(b + 8));
        break;
      }
    }
  }
  if (foundPc >= 0) {
    size_t victim = 0;
    for (size_t i = 1; i < kLabelCacheSize; ++i) {
      if (labelCache_[i].stamp < labelCache_[victim].stamp) victim = i;
    }
    labelCache_[victim] = LabelCacheEntry{sceneIdx, name, foundPc, ++labelCacheTick_};
  }
  return foundPc;
}

}  // namespace vnp2
