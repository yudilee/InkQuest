// VnPack.cpp - .vnpack v1 reader with streaming row-by-row PackBits decode.
#include "VnPack.h"

#include <algorithm>
#include <cstring>

namespace vnp {
namespace {

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

uint32_t rd32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

size_t skipWs(const std::string& s, size_t pos) {
  while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) ++pos;
  return pos;
}

bool parseJsonString(const std::string& s, size_t& pos, std::string& out) {
  out.clear();
  pos = skipWs(s, pos);
  if (pos >= s.size() || s[pos] != '"') return false;
  ++pos;
  while (pos < s.size()) {
    const char c = s[pos++];
    if (c == '"') return true;
    if (c == '\\' && pos < s.size()) {
      const char esc = s[pos++];
      switch (esc) {
        case '"': out.push_back('"'); break;
        case '\\': out.push_back('\\'); break;
        case '/': out.push_back('/'); break;
        case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break;
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'u': {
          if (pos + 4 <= s.size()) {
            uint32_t cp = 0;
            bool ok = true;
            for (int k = 0; k < 4; ++k) {
              const char hc = s[pos + k];
              cp <<= 4;
              if (hc >= '0' && hc <= '9') cp |= static_cast<uint32_t>(hc - '0');
              else if (hc >= 'a' && hc <= 'f') cp |= static_cast<uint32_t>(hc - 'a' + 10);
              else if (hc >= 'A' && hc <= 'F') cp |= static_cast<uint32_t>(hc - 'A' + 10);
              else { ok = false; break; }
            }
            if (ok) {
              pos += 4;
              if (cp < 0x80u) {
                out.push_back(static_cast<char>(cp));
              } else if (cp < 0x800u) {
                out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
                out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
              } else {
                out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
                out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
              }
              break;
            }
          }
          out.push_back('u');
          break;
        }
        default: out.push_back(esc); break;
      }
      continue;
    }
    out.push_back(c);
  }
  return false;
}

bool parseJsonInt(const std::string& s, size_t& pos, int64_t& out) {
  pos = skipWs(s, pos);
  if (pos >= s.size()) return false;
  bool neg = false;
  if (s[pos] == '-') {
    neg = true;
    ++pos;
  }
  if (pos >= s.size() || s[pos] < '0' || s[pos] > '9') return false;
  int64_t v = 0;
  while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
    v = v * 10 + (s[pos] - '0');
    ++pos;
  }
  out = neg ? -v : v;
  return true;
}

void skipJsonValue(const std::string& s, size_t& pos) {
  pos = skipWs(s, pos);
  if (pos >= s.size()) return;
  const char c = s[pos];
  if (c == '"') {
    std::string dummy;
    parseJsonString(s, pos, dummy);
    return;
  }
  if (c == '{' || c == '[') {
    const char open = c;
    const char close = (c == '{') ? '}' : ']';
    int depth = 0;
    bool inStr = false;
    while (pos < s.size()) {
      const char ch = s[pos++];
      if (inStr) {
        if (ch == '\\' && pos < s.size()) {
          ++pos;
        } else if (ch == '"') {
          inStr = false;
        }
      } else {
        if (ch == '"') inStr = true;
        else if (ch == open) ++depth;
        else if (ch == close && --depth == 0) break;
      }
    }
    return;
  }
  while (pos < s.size() && s[pos] != ',' && s[pos] != '}' && s[pos] != ']') ++pos;
}

void parseMetaHeader(const std::string& json, uint32_t assetCount, uint32_t codeCount,
                     std::string& titleOut, int32_t& titleAssetOut,
                     std::vector<Pack::ChapterEntry>& chaptersOut) {
  titleOut.clear();
  titleAssetOut = -1;
  chaptersOut.clear();

  size_t pos = skipWs(json, 0);
  if (pos >= json.size() || json[pos] != '{') return;
  ++pos;
  while (pos < json.size()) {
    pos = skipWs(json, pos);
    if (pos >= json.size() || json[pos] == '}') break;
    if (json[pos] == ',') {
      ++pos;
      continue;
    }
    std::string key;
    if (!parseJsonString(json, pos, key)) break;
    pos = skipWs(json, pos);
    if (pos >= json.size() || json[pos] != ':') break;
    ++pos;
    pos = skipWs(json, pos);

    if (key == "title") {
      parseJsonString(json, pos, titleOut);
    } else if (key == "title_frame") {
      int64_t val = -1;
      if (parseJsonInt(json, pos, val) && val >= 0 && static_cast<uint64_t>(val) < assetCount) {
        titleAssetOut = static_cast<int32_t>(val);
      }
    } else if (key == "chapters" && pos < json.size() && json[pos] == '[') {
      ++pos;
      while (pos < json.size()) {
        pos = skipWs(json, pos);
        if (pos >= json.size() || json[pos] == ']') {
          if (pos < json.size()) ++pos;
          break;
        }
        if (json[pos] == ',') {
          ++pos;
          continue;
        }
        if (json[pos] != '{') {
          skipJsonValue(json, pos);
          continue;
        }
        ++pos;
        std::string chName;
        int64_t chPc = -1;
        while (pos < json.size()) {
          pos = skipWs(json, pos);
          if (pos >= json.size() || json[pos] == '}') {
            if (pos < json.size()) ++pos;
            break;
          }
          if (json[pos] == ',') {
            ++pos;
            continue;
          }
          std::string ck;
          if (!parseJsonString(json, pos, ck)) break;
          pos = skipWs(json, pos);
          if (pos >= json.size() || json[pos] != ':') break;
          ++pos;
          if (ck == "name") parseJsonString(json, pos, chName);
          else if (ck == "pc") parseJsonInt(json, pos, chPc);
          else skipJsonValue(json, pos);
        }
        if (!chName.empty() && chPc >= 0 && static_cast<uint64_t>(chPc) < codeCount &&
            chaptersOut.size() < 32) {
          chaptersOut.push_back(Pack::ChapterEntry{std::move(chName), static_cast<uint32_t>(chPc)});
        }
      }
    } else {
      skipJsonValue(json, pos);
    }
  }
}

}  // namespace

uint64_t Pack::fnv1a(const uint8_t* data, size_t len) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < len; ++i) {
    h ^= data[i];
    h *= 1099511628211ull;
  }
  return h;
}

bool unpackBits(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstLen, size_t* written) {
  size_t i = 0, o = 0;
  while (i < srcLen && o < dstLen) {
    uint8_t ctrl = src[i++];
    if (ctrl < 128) {
      const size_t room = dstLen - o;
      const size_t count = std::min(static_cast<size_t>(ctrl) + 1, room);
      if (i + count > srcLen) return false;
      std::memcpy(dst + o, src + i, count);
      i += count;
      o += count;
    } else if (ctrl > 128) {
      const size_t room = dstLen - o;
      const size_t count = std::min(257 - static_cast<size_t>(ctrl), room);
      if (i >= srcLen) return false;
      std::memset(dst + o, src[i++], count);
      o += count;
    }
  }
  if (written) *written = o;
  return o == dstLen;
}

bool Pack::open(Source& src, std::string* err) {
  src_ = &src;
  auto fail = [&](const std::string& msg) {
    if (err) *err = msg;
    return false;
  };

  const uint64_t fileSize = src.size();
  if (fileSize < kHeaderSize) return fail("file shorter than the header");

  uint8_t h[kHeaderSize];
  if (!src.readAt(0, h, kHeaderSize)) return fail("cannot read header");
  if (std::memcmp(h, kMagic, 4) != 0) return fail("bad magic, not a .vnpack");
  const uint16_t version = rd16(h + 4);
  if (version != kVersion) return fail("unsupported pack version " + std::to_string(version));

  const uint32_t strOff = rd32(h + 8), strLen = rd32(h + 12);
  const uint32_t codeOff = rd32(h + 16), codeLen = rd32(h + 20);
  const uint32_t assetOff = rd32(h + 24), assetLen = rd32(h + 28), assetCount = rd32(h + 32);
  const uint32_t choiceOff = rd32(h + 36), choiceLen = rd32(h + 40), choiceCount = rd32(h + 44);
  const uint32_t metaOff = rd32(h + 48), metaLen = rd32(h + 52);
  screenW_ = rd16(h + 56);
  screenH_ = rd16(h + 58);
  bandY_ = rd16(h + 60);
  bandH_ = rd16(h + 62);

  struct Sec {
    const char* name;
    uint32_t off, len;
  };
  const Sec sections[] = {{"strtab", strOff, strLen},
                          {"script", codeOff, codeLen},
                          {"assets", assetOff, assetLen},
                          {"choices", choiceOff, choiceLen},
                          {"meta", metaOff, metaLen}};
  for (const auto& s : sections) {
    if (s.off < kHeaderSize || static_cast<uint64_t>(s.off) + s.len > fileSize) {
      return fail(std::string(s.name) + " section out of bounds");
    }
  }
  if (codeLen % kInsnSize != 0) return fail("script length is not a multiple of 7");
  if (assetLen != assetCount * kAssetEntry) return fail("asset table size mismatch");
  if (choiceLen != choiceCount * kChoiceEntry) return fail("choice table size mismatch");

  if (strLen < 4) return fail("string section truncated");
  uint8_t countBuf[4];
  if (!src.readAt(strOff, countBuf, 4)) return fail("cannot read string count");
  const uint32_t strCount = rd32(countBuf);
  if (4 + static_cast<uint64_t>(strCount) * 8 > strLen) return fail("string table overruns");

  fileSize_ = fileSize;
  strOff_ = strOff;
  strLen_ = strLen;
  strCount_ = strCount;
  strDataStart_ = static_cast<uint64_t>(strOff) + 4 + static_cast<uint64_t>(strCount) * 8;
  codeOff_ = codeOff;
  codeCount_ = codeLen / kInsnSize;
  choiceOff_ = choiceOff;
  choiceCount_ = choiceCount;
  assetOff_ = assetOff;
  assetCount_ = assetCount;
  insnCacheStart_ = 0xFFFFFFFFu;
  insnCacheCount_ = 0;
  cachedAssetIdx_ = -1;
  maxVarCount_ = 16;

  // Separate low-offset index reads (strings, script, choices, asset table)
  // from high-offset frame/meta reads so two SD file handles never backward-seek.
  src.setDataSplit(static_cast<uint64_t>(assetOff_) + static_cast<uint64_t>(assetCount_) * kAssetEntry);

  title_.clear();
  titleAsset_ = -1;
  chapters_.clear();
  if (metaLen > 0) {
    const uint32_t cap = std::min<uint32_t>(metaLen, 4096u);
    std::string metaHead(cap, '\0');
    if (src.readAt(metaOff, &metaHead[0], cap)) {
      parseMetaHeader(metaHead, assetCount_, codeCount_, title_, titleAsset_, chapters_);
    }
  }
  return true;
}

std::string Pack::readString(uint32_t id) const {
  if (!src_ || id >= strCount_) return {};
  uint8_t tab[8];
  if (!src_->readAt(static_cast<uint64_t>(strOff_) + 4 + static_cast<uint64_t>(id) * 8, tab, sizeof(tab))) {
    return {};
  }
  const uint32_t off = rd32(tab);
  const uint32_t len = rd32(tab + 4);
  if (len == 0 || len > 65536u) return {};
  if (strDataStart_ + off + len > static_cast<uint64_t>(strOff_) + strLen_) return {};
  std::string s(len, '\0');
  if (!src_->readAt(strDataStart_ + off, &s[0], len)) return {};
  return s;
}

bool Pack::readInsn(uint32_t pc, Insn& out) const {
  if (!src_ || pc >= codeCount_) return false;
  if (insnCacheStart_ == 0xFFFFFFFFu || pc < insnCacheStart_ || pc >= insnCacheStart_ + insnCacheCount_) {
    const uint32_t count = std::min<uint32_t>(36u, codeCount_ - pc);
    if (!src_->readAt(static_cast<uint64_t>(codeOff_) + uint64_t(pc) * kInsnSize, insnCache_,
                      count * kInsnSize)) {
      insnCacheStart_ = 0xFFFFFFFFu;
      insnCacheCount_ = 0;
      return false;
    }
    insnCacheStart_ = pc;
    insnCacheCount_ = count;
  }
  const uint8_t* raw = insnCache_ + (pc - insnCacheStart_) * kInsnSize;
  out.op = raw[0];
  out.a = rd16(raw + 1);
  out.b = rd32(raw + 3);
  return true;
}

bool Pack::readChoice(uint32_t index, Choice& out) const {
  if (!src_ || index >= choiceCount_) return false;
  uint8_t raw[kChoiceEntry];
  if (!src_->readAt(static_cast<uint64_t>(choiceOff_) + uint64_t(index) * kChoiceEntry, raw, kChoiceEntry)) {
    return false;
  }
  out.text = rd32(raw);
  out.varId = rd16(raw + 4);
  out.op = raw[6];
  out.val = static_cast<int16_t>(rd16(raw + 8));
  out.target = rd32(raw + 10);
  return true;
}

bool Pack::readAsset(size_t index, Asset& out) const {
  if (!src_ || index >= assetCount_) return false;
  if (static_cast<int32_t>(index) == cachedAssetIdx_) {
    out = cachedAsset_;
    return true;
  }
  uint8_t raw[kAssetEntry];
  if (!src_->readAt(static_cast<uint64_t>(assetOff_) + uint64_t(index) * kAssetEntry, raw, kAssetEntry)) {
    return false;
  }
  out.nameId = rd32(raw);
  out.kind = raw[4];
  out.w = rd16(raw + 5);
  out.h = rd16(raw + 7);
  out.format = raw[9];
  out.off = rd32(raw + 10);
  out.len = rd32(raw + 14);
  out.maskOff = rd32(raw + 18);
  out.maskLen = rd32(raw + 22);
  if (static_cast<uint64_t>(out.off) + out.len > fileSize_) return false;
  cachedAssetIdx_ = static_cast<int32_t>(index);
  cachedAsset_ = out;
  return true;
}

bool Pack::decodeAssetRows(size_t index, const RowCallback& onRow, std::string* err, int plane) const {
  Asset a{};
  if (!readAsset(index, a)) {
    if (err) *err = "asset index out of range";
    return false;
  }
  const size_t rowBytes = static_cast<size_t>((a.w + 7) / 8);
  if (rowBytes == 0 || rowBytes > 256 || a.h == 0) {
    if (err) *err = "invalid asset geometry";
    return false;
  }
  const size_t need = rowBytes * a.h;

  uint8_t rowBuf[256];
  if (a.format == 0) {
    if (a.len < need) {
      if (err) *err = "raw asset shorter than its geometry needs";
      return false;
    }
    for (uint16_t y = 0; y < a.h; ++y) {
      if (!src_->readAt(static_cast<uint64_t>(a.off) + uint64_t(y) * rowBytes, rowBuf,
                        uint32_t(rowBytes))) {
        if (err) *err = "cannot read raw asset row";
        return false;
      }
      if (onRow) onRow(y, rowBuf, a.w);
    }
    return true;
  }
  if (a.format != 1 && a.format != 2) {
    if (err) *err = "unknown asset format " + std::to_string(a.format);
    return false;
  }
  if (a.format == 1 && plane != 0) {
    if (err) *err = "no secondary plane in 1-bit asset";
    return false;
  }
  if (plane < 0 || plane > 2) {
    if (err) *err = "plane out of range";
    return false;
  }

  tailExcess_ = 0;
  // Fast path: format == 2 packs plane offsets in maskOff / maskLen so we jump
  // directly to the requested plane without decoding preceding planes.
  uint32_t startOff = 0;
  uint32_t streamLen = a.len;
  int startPlane = 0;
  if (a.format == 2 && a.maskOff > 0 && a.maskLen > a.maskOff && a.maskLen < a.len) {
    startPlane = plane;
    if (plane == 0) {
      startOff = 0;
      streamLen = a.maskOff;
    } else if (plane == 1) {
      startOff = a.maskOff;
      streamLen = a.maskLen - a.maskOff;
    } else {
      startOff = a.maskLen;
      streamLen = a.len - a.maskLen;
    }
  }

  uint8_t chunk[1024];
  uint32_t readPos = 0, chunkPos = 0, chunkAvail = 0;
  auto getByte = [&](uint8_t& out) -> bool {
    if (chunkPos >= chunkAvail) {
      if (readPos >= streamLen) return false;
      const uint32_t n = std::min<uint32_t>(sizeof(chunk), streamLen - readPos);
      if (!src_->readAt(static_cast<uint64_t>(a.off) + startOff + readPos, chunk, n)) return false;
      readPos += n;
      chunkPos = 0;
      chunkAvail = n;
    }
    out = chunk[chunkPos++];
    return true;
  };

  for (int p = startPlane; p <= plane; ++p) {
    size_t o = 0;
    size_t rowFill = 0;
    int curY = 0;
    auto pushBytes = [&](const uint8_t* data, size_t n, uint8_t fillVal, bool isRepeat) {
      size_t done = 0;
      while (done < n) {
        const size_t take = std::min(n - done, rowBytes - rowFill);
        if (p == plane) {
          if (isRepeat) std::memset(rowBuf + rowFill, fillVal, take);
          else std::memcpy(rowBuf + rowFill, data + done, take);
        }
        rowFill += take;
        done += take;
        if (rowFill == rowBytes) {
          if (p == plane && onRow) onRow(curY, rowBuf, a.w);
          ++curY;
          rowFill = 0;
        }
      }
    };

    while (o < need) {
      uint8_t ctrl = 0;
      if (!getByte(ctrl)) {
        if (err) *err = "PackBits stream ends early";
        return false;
      }
      if (ctrl < 128) {
        const size_t count = static_cast<size_t>(ctrl) + 1;
        const size_t room = need - o;
        const size_t wanted = std::min(count, room);
        if (count > room) tailExcess_ = count - room;
        size_t done = 0;
        while (done < wanted) {
          if (chunkPos >= chunkAvail) {
            uint8_t b = 0;
            if (!getByte(b)) {
              if (err) *err = "PackBits literal truncated";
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
        if (wanted < count) break;
      } else if (ctrl > 128) {
        const size_t count = 257 - static_cast<size_t>(ctrl);
        uint8_t v = 0;
        if (!getByte(v)) {
          if (err) *err = "PackBits repeat byte missing";
          return false;
        }
        const size_t room = need - o;
        const size_t wanted = std::min(count, room);
        if (count > room) tailExcess_ = count - room;
        pushBytes(nullptr, wanted, v, true);
        o += wanted;
        if (wanted < count) break;
      }
    }
  }
  return true;
}

bool Pack::decodeAssetRowsAbsolute(size_t index, int planeAbs, const RowCallback& onRow,
                                   std::string* err) const {
  Asset a{};
  if (!readAsset(index, a)) {
    if (err) *err = "asset index out of range";
    return false;
  }
  if (a.format != 2 || (planeAbs != 1 && planeAbs != 2)) {
    if (err) *err = "decodeAssetRowsAbsolute requires format 2 and planeAbs 1 or 2";
    return false;
  }
  const size_t rowBytes = static_cast<size_t>((a.w + 7) / 8);
  if (rowBytes == 0 || rowBytes > 256 || a.h == 0) {
    if (err) *err = "invalid asset geometry";
    return false;
  }
  if (!(a.maskOff > 0 && a.maskLen > a.maskOff && a.maskLen < a.len)) {
    // Legacy packed-together fallback: just emit plane 0 (BW).
    return decodeAssetRows(index, onRow, err, 0);
  }

  struct PlaneReader {
    Source* src = nullptr;
    uint64_t baseOff = 0;
    uint32_t totalLen = 0;
    uint32_t readPos = 0;
    uint32_t chunkPos = 0;
    uint32_t chunkAvail = 0;
    uint8_t chunk[512]{};
    uint8_t runLeft = 0;
    bool runRepeat = false;
    uint8_t runByte = 0;

    bool nextByte(uint8_t& out) {
      if (chunkPos >= chunkAvail) {
        if (readPos >= totalLen) return false;
        const uint32_t n = std::min<uint32_t>(sizeof(chunk), totalLen - readPos);
        if (!src->readAt(baseOff + readPos, chunk, n)) return false;
        readPos += n;
        chunkPos = 0;
        chunkAvail = n;
      }
      out = chunk[chunkPos++];
      return true;
    }

    bool readRow(uint8_t* dst, size_t nBytes) {
      size_t o = 0;
      while (o < nBytes) {
        if (runLeft == 0) {
          uint8_t ctrl = 0;
          while (true) {
            if (!nextByte(ctrl)) return false;
            if (ctrl != 128) break;
          }
          if (ctrl < 128) {
            runRepeat = false;
            runLeft = static_cast<uint8_t>(ctrl + 1);
          } else {
            runRepeat = true;
            runLeft = static_cast<uint8_t>(257 - ctrl);
            if (!nextByte(runByte)) return false;
          }
        }
        const size_t take = std::min<size_t>(runLeft, nBytes - o);
        if (runRepeat) {
          std::memset(dst + o, runByte, take);
        } else {
          for (size_t k = 0; k < take; ++k) {
            if (!nextByte(dst[o + k])) return false;
          }
        }
        o += take;
        runLeft = static_cast<uint8_t>(runLeft - take);
      }
      return true;
    }
  };

  PlaneReader rBw{src_, a.off, a.maskOff};
  PlaneReader rLsb{src_, static_cast<uint64_t>(a.off) + a.maskOff, a.maskLen - a.maskOff};
  PlaneReader rMsb{src_, static_cast<uint64_t>(a.off) + a.maskLen, a.len - a.maskLen};

  uint8_t rowBw[256], rowLsb[256], rowMsb[256], outRow[256];
  for (uint16_t y = 0; y < a.h; ++y) {
    if (!rBw.readRow(rowBw, rowBytes) || !rLsb.readRow(rowLsb, rowBytes)) {
      if (err) *err = "absolute grayscale stream truncated";
      return false;
    }
    if (planeAbs == 2 && !rMsb.readRow(rowMsb, rowBytes)) {
      if (err) *err = "absolute grayscale MSB stream truncated";
      return false;
    }
    for (size_t i = 0; i < rowBytes; ++i) {
      outRow[i] = (planeAbs == 1)
                      ? static_cast<uint8_t>(rowBw[i] | rowLsb[i])
                      : static_cast<uint8_t>(rowBw[i] | (rowMsb[i] & ~rowLsb[i]));
    }
    if (onRow) onRow(y, outRow, a.w);
  }
  return true;
}

bool Pack::readPlane0Blob(size_t index, std::vector<uint8_t>& out, size_t maxBytes) const {
  out.clear();
  Asset a{};
  if (!readAsset(index, a)) return false;
  if (a.format != 2 || a.maskOff == 0 || a.maskOff > maxBytes || a.maskOff >= a.len) return false;
  out.resize(a.maskOff);
  if (!src_->readAt(a.off, out.data(), a.maskOff)) {
    out.clear();
    return false;
  }
  return true;
}

bool Pack::decodePackBitsRows(const uint8_t* src, size_t srcLen, uint16_t w, uint16_t h,
                              const RowCallback& onRow, std::string* err) const {
  if (!src || srcLen == 0) {
    if (err) *err = "empty PackBits buffer";
    return false;
  }
  const size_t rowBytes = static_cast<size_t>((w + 7) / 8);
  if (rowBytes == 0 || rowBytes > 256 || h == 0) {
    if (err) *err = "invalid asset geometry";
    return false;
  }
  const size_t need = rowBytes * h;
  uint8_t rowBuf[256];
  size_t srcPos = 0, o = 0, rowFill = 0;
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
        if (onRow) onRow(curY, rowBuf, w);
        ++curY;
        rowFill = 0;
      }
    }
  };
  while (o < need) {
    if (srcPos >= srcLen) {
      if (err) *err = "PackBits buffer ends early";
      return false;
    }
    const uint8_t ctrl = src[srcPos++];
    if (ctrl < 128) {
      const size_t count = static_cast<size_t>(ctrl) + 1;
      if (srcPos + count > srcLen) {
        if (err) *err = "PackBits literal truncated";
        return false;
      }
      const size_t wanted = std::min(count, need - o);
      pushBytes(src + srcPos, wanted, 0, false);
      srcPos += count;
      o += wanted;
    } else if (ctrl > 128) {
      const size_t count = 257 - static_cast<size_t>(ctrl);
      if (srcPos >= srcLen) {
        if (err) *err = "PackBits repeat byte missing";
        return false;
      }
      const uint8_t v = src[srcPos++];
      const size_t wanted = std::min(count, need - o);
      pushBytes(nullptr, wanted, v, true);
      o += wanted;
    }
  }
  return true;
}

bool Pack::decodeAssetInto(size_t index, uint8_t* dst, size_t dstCapacity, std::string* err) const {
  Asset a{};
  if (!readAsset(index, a)) {
    if (err) *err = "asset index out of range";
    return false;
  }
  const size_t rowBytes = static_cast<size_t>((a.w + 7) / 8);
  if (dstCapacity < rowBytes * a.h) {
    if (err) *err = "destination buffer smaller than the asset";
    return false;
  }
  return decodeAssetRows(
      index,
      [dst, rowBytes](int y, const uint8_t* row, uint16_t) {
        std::memcpy(dst + size_t(y) * rowBytes, row, rowBytes);
      },
      err, 0);
}

}  // namespace vnp
