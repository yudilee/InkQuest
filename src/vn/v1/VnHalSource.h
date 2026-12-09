// VnHalSource.h - the device's byte source for .vnpack v1: a HalFile on the SD card.
#pragma once

#include <HalStorage.h>

#include <climits>
#include <cstdint>
#include <string>

#include "VnPack.h"

namespace vnp {

class HalSource final : public Source {
 public:
  HalSource() = default;
  ~HalSource() override {
    dataFile_.close();
    indexFile_.close();
  }

  bool open(const std::string& path, const char* module = "VN") {
    dataFile_.close();
    indexFile_.close();
    hasDataFile_ = false;
    indexPos_ = UINT64_MAX;
    dataPos_ = UINT64_MAX;
    splitOff_ = UINT64_MAX;

    if (!Storage.openFileForRead(module, path, indexFile_)) return false;
    size_ = indexFile_.fileSize64();
    indexPos_ = 0;
    if (size_ == 0) return false;

    if (Storage.openFileForRead(module, path, dataFile_)) {
      hasDataFile_ = true;
      dataPos_ = 0;
    }
    return true;
  }

  uint64_t size() const override { return size_; }

  void setDataSplit(uint64_t splitOff) override { splitOff_ = splitOff; }

  bool readAt(uint64_t off, void* dst, uint32_t len) override {
    if (len == 0) return true;
    const bool useData = hasDataFile_ && off >= splitOff_;
    HalFile& f = useData ? dataFile_ : indexFile_;
    uint64_t& pos = useData ? dataPos_ : indexPos_;
    if (pos != off) {
      if (!f.seek64(off)) {
        pos = UINT64_MAX;
        return false;
      }
      pos = off;
    }
    const int got = f.read(dst, len);
    if (got != static_cast<int>(len)) {
      pos = UINT64_MAX;
      return false;
    }
    pos = off + len;
    return true;
  }

 private:
  HalFile indexFile_;
  HalFile dataFile_;
  uint64_t size_ = 0;
  uint64_t splitOff_ = UINT64_MAX;
  uint64_t indexPos_ = UINT64_MAX;
  uint64_t dataPos_ = UINT64_MAX;
  bool hasDataFile_ = false;
};

}  // namespace vnp
