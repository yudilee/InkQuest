#pragma once

#include <HalStorage.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>

namespace fishpet {

constexpr char kSavePath[] = "/.crosspoint/fishpet.dat";
constexpr uint8_t kMagic[4] = {'F', 'S', 'H', '2'};

inline const char* stageName(uint8_t s) {
  switch (s) {
    case 0: return "Egg";
    case 1: return "Fry";
    case 2: return "Goldfish";
    case 3: return "Guppy";
    case 4: return "Betta";
    case 5: return "Molly";
    default: return "Fish";
  }
}

inline void awardCare(uint32_t pts) {
  if (pts == 0) return;
  uint8_t buf[28];
  std::memset(buf, 0, sizeof(buf));
  bool loaded = false;
  HalFile rf;
  if (Storage.openFileForRead("FISH", kSavePath, rf)) {
    loaded = (rf.read(buf, sizeof(buf)) == sizeof(buf) && std::memcmp(buf, kMagic, 4) == 0);
    rf.close();
  }
  if (!loaded) {
    std::memcpy(buf, kMagic, 4);
    buf[4] = 0;   // Egg
    buf[5] = 80;  // hunger
    buf[6] = 12;  // algae
    buf[7] = 85;  // happy
  }
  uint32_t care = 0;
  std::memcpy(&care, buf + 16, 4);
  care += pts;
  std::memcpy(buf + 16, &care, 4);
  buf[7] = static_cast<uint8_t>(std::min<int>(100, int(buf[7]) + 2));

  HalFile wf;
  if (Storage.openFileForWrite("FISH", kSavePath, wf)) {
    wf.write(buf, sizeof(buf));
    wf.close();
  }
}

inline std::string readSummary() {
  uint8_t buf[28];
  HalFile rf;
  if (!Storage.openFileForRead("FISH", kSavePath, rf)) return "";
  const int n = rf.read(buf, sizeof(buf));
  rf.close();
  if (n != sizeof(buf) || std::memcmp(buf, kMagic, 4) != 0) return "";
  const char* mood = buf[8] ? "Sick" : (buf[7] >= 60 ? "Happy" : "Bored");
  return std::string(stageName(buf[4])) + " • " + mood;
}

}  // namespace fishpet
