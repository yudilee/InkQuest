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

  std::vector<uint8_t> strTable(static_cast<size_t>(strCount) * 8);
  if (strCount &&
      !src.readAt(strOff + 4, strTable.data(), static_cast<uint32_t>(strTable.size()))) {
    return fail("cannot read string table");
  }
  const uint64_t dataStart = static_cast<uint64_t>(strOff) + 4 + strTable.size();
  strings_.reserve(strCount);
  for (uint32_t i = 0; i < strCount; ++i) {
    const uint32_t off = rd32(&strTable[i * 8]);
    const uint32_t len = rd32(&strTable[i * 8 + 4]);
    if (dataStart + off + len > static_cast<uint64_t>(strOff) + strLen) {
      return fail("string " + std::to_string(i) + " out of bounds");
    }
    std::string s(len, '\0');
    if (len && !src.readAt(dataStart + off, &s[0], len)) return fail("cannot read string data");
    strings_.push_back(std::move(s));
  }

  code_.reserve(codeLen / kInsnSize);
  for (uint32_t i = 0; i < codeLen / kInsnSize; ++i) {
    uint8_t raw[kInsnSize];
    if (!src.readAt(codeOff + i * kInsnSize, raw, kInsnSize)) return fail("cannot read script");
    code_.push_back(Insn{raw[0], rd16(raw + 1), rd32(raw + 3)});
  }

  choices_.reserve(choiceCount);
  for (uint32_t i = 0; i < choiceCount; ++i) {
    uint8_t raw[kChoiceEntry];
    if (!src.readAt(choiceOff + i * kChoiceEntry, raw, kChoiceEntry)) {
      return fail("cannot read choices");
    }
    Choice c;
    c.text = rd32(raw);
    c.varId = rd16(raw + 4);
    c.op = raw[6];
    c.val = static_cast<int16_t>(rd16(raw + 8));
    c.target = rd32(raw + 12);
    choices_.push_back(c);
  }

  assets_.reserve(assetCount);
  for (uint32_t i = 0; i < assetCount; ++i) {
    uint8_t raw[kAssetEntry];
    if (!src.readAt(assetOff + i * kAssetEntry, raw, kAssetEntry)) {
      return fail("cannot read asset entry");
    }
    Asset a;
    a.nameId = rd32(raw);
    a.kind = raw[4];
    a.w = rd16(raw + 5);
    a.h = rd16(raw + 7);
    a.format = raw[9];
    a.off = rd32(raw + 10);
    a.len = rd32(raw + 14);
    a.maskOff = rd32(raw + 18);
    a.maskLen = rd32(raw + 22);
    if (static_cast<uint64_t>(a.off) + a.len > fileSize) {
      return fail("asset " + std::to_string(i) + " data out of bounds");
    }
    assets_.push_back(a);
  }
  return true;
}

bool Pack::decodeAssetRows(size_t index, const RowCallback& onRow, std::string* err, int plane) const {
  if (index >= assets_.size()) {
    if (err) *err = "asset index out of range";
    return false;
  }
  const Asset& a = assets_[index];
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

  uint8_t chunk[256];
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
  if (index >= assets_.size()) {
    if (err) *err = "asset index out of range";
    return false;
  }
  const Asset& a = assets_[index];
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
    uint8_t chunk[128]{};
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

bool Pack::decodeAssetInto(size_t index, uint8_t* dst, size_t dstCapacity, std::string* err) const {
  if (index >= assets_.size()) {
    if (err) *err = "asset index out of range";
    return false;
  }
  const Asset& a = assets_[index];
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
