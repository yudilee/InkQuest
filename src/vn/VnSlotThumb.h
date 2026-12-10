#pragma once

#include <GfxRenderer.h>
#include <HalStorage.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace vnthumb {

constexpr int kSlotCount = 12;

struct Thumb {
  uint16_t w = 0;
  uint16_t h = 0;
  std::vector<uint8_t> bits;  // 1 bit per pixel, MSB first, 1 = black, 0 = white
};

inline bool readFbBlack(const uint8_t* fb, GfxRenderer::Orientation ori, int x, int y, int panelW, int panelH) {
  int phyX = x;
  int phyY = y;
  switch (ori) {
    case GfxRenderer::Portrait:
      phyX = y;
      phyY = panelH - 1 - x;
      break;
    case GfxRenderer::LandscapeClockwise:
      phyX = panelW - 1 - x;
      phyY = panelH - 1 - y;
      break;
    case GfxRenderer::PortraitInverted:
      phyX = panelW - 1 - y;
      phyY = x;
      break;
    case GfxRenderer::LandscapeCounterClockwise:
    default:
      break;
  }
  if (phyX < 0 || phyX >= panelW || phyY < 0 || phyY >= panelH) return false;
  const uint32_t rowBytes = static_cast<uint32_t>(panelW / 8);
  const uint8_t byte = fb[static_cast<uint32_t>(phyY) * rowBytes + static_cast<uint32_t>(phyX / 8)];
  return ((byte >> (7 - (phyX & 7))) & 1u) == 0;
}

inline bool capture(const GfxRenderer& renderer, Thumb& out) {
  const uint8_t* fb = renderer.getFrameBuffer();
  if (!fb) return false;
  const int W = renderer.getScreenWidth();
  const int H = renderer.getScreenHeight();
  const auto ori = renderer.getOrientation();
  const bool isPortrait = (ori == GfxRenderer::Portrait || ori == GfxRenderer::PortraitInverted);
  const int panelW = isPortrait ? H : W;
  const int panelH = isPortrait ? W : H;

  // Target thumbnail size (~1.1 KB): 120x72 in landscape, 72x120 in portrait.
  out.w = isPortrait ? 72 : 120;
  out.h = isPortrait ? 120 : 72;
  const size_t totalBits = static_cast<size_t>(out.w) * out.h;
  out.bits.assign((totalBits + 7) / 8, 0);

  for (int ty = 0; ty < out.h; ++ty) {
    const int sy0 = (ty * H) / out.h;
    const int sy1 = std::min(H - 1, sy0 + std::max(1, H / out.h / 2));
    for (int tx = 0; tx < out.w; ++tx) {
      const int sx0 = (tx * W) / out.w;
      const int sx1 = std::min(W - 1, sx0 + std::max(1, W / out.w / 2));
      int dark = 0;
      if (readFbBlack(fb, ori, sx0, sy0, panelW, panelH)) ++dark;
      if (readFbBlack(fb, ori, sx1, sy0, panelW, panelH)) ++dark;
      if (readFbBlack(fb, ori, sx0, sy1, panelW, panelH)) ++dark;
      if (readFbBlack(fb, ori, sx1, sy1, panelW, panelH)) ++dark;
      if (dark >= 2) {
        const size_t bitIdx = static_cast<size_t>(ty) * out.w + static_cast<size_t>(tx);
        out.bits[bitIdx >> 3] |= static_cast<uint8_t>(0x80u >> (bitIdx & 7u));
      }
    }
  }
  return true;
}

inline bool save(const std::string& path, const Thumb& t) {
  if (t.w == 0 || t.h == 0 || t.bits.empty()) return false;
  HalFile f;
  if (!Storage.openFileForWrite("VNTH", path, f)) return false;
  uint8_t hdr[8] = {'V', 'N', 'T', 'H',
                    static_cast<uint8_t>(t.w & 0xFFu), static_cast<uint8_t>((t.w >> 8) & 0xFFu),
                    static_cast<uint8_t>(t.h & 0xFFu), static_cast<uint8_t>((t.h >> 8) & 0xFFu)};
  const size_t w1 = f.write(hdr, 8);
  const size_t w2 = f.write(t.bits.data(), t.bits.size());
  f.close();
  return w1 == 8 && w2 == t.bits.size();
}

inline bool load(const std::string& path, Thumb& out) {
  out.w = 0;
  out.h = 0;
  out.bits.clear();
  HalFile f;
  if (!Storage.openFileForRead("VNTH", path, f)) return false;
  uint8_t hdr[8];
  if (f.read(hdr, 8) != 8 || std::memcmp(hdr, "VNTH", 4) != 0) {
    f.close();
    return false;
  }
  const uint16_t w = static_cast<uint16_t>(hdr[4] | (hdr[5] << 8));
  const uint16_t h = static_cast<uint16_t>(hdr[6] | (hdr[7] << 8));
  if (w == 0 || h == 0 || w > 160 || h > 160) {
    f.close();
    return false;
  }
  const size_t nBytes = (static_cast<size_t>(w) * h + 7) / 8;
  out.bits.resize(nBytes);
  const size_t got = f.read(out.bits.data(), nBytes);
  f.close();
  if (got != nBytes) {
    out.bits.clear();
    return false;
  }
  out.w = w;
  out.h = h;
  return true;
}

inline void draw(GfxRenderer& renderer, int x, int y, const Thumb& t, bool invert = false) {
  if (t.w == 0 || t.h == 0 || t.bits.empty()) return;
  renderer.fillRect(x, y, t.w, t.h, invert);
  for (int ty = 0; ty < t.h; ++ty) {
    for (int tx = 0; tx < t.w; ++tx) {
      const size_t bitIdx = static_cast<size_t>(ty) * t.w + static_cast<size_t>(tx);
      const bool black = (t.bits[bitIdx >> 3] & (0x80u >> (bitIdx & 7u))) != 0;
      if (black) {
        renderer.drawPixel(x + tx, y + ty, !invert);
      }
    }
  }
  renderer.drawRect(x - 1, y - 1, t.w + 2, t.h + 2, !invert);
}

}  // namespace vnthumb
