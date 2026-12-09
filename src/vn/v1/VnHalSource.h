// VnHalSource.h - the device's byte source for .vnpack v1: a HalFile on the SD card.
#pragma once

#include <HalStorage.h>

#include <cstdint>
#include <string>

#include "VnPack.h"

namespace vnp {

class HalSource final : public Source {
 public:
  HalSource() = default;
  ~HalSource() override { file_.close(); }

  bool open(const std::string& path, const char* module = "VN") {
    if (!Storage.openFileForRead(module, path, file_)) return false;
    size_ = file_.fileSize64();
    return size_ > 0;
  }

  uint64_t size() const override { return size_; }

  bool readAt(uint64_t off, void* dst, uint32_t len) override {
    if (!file_.seek64(off)) return false;
    return file_.read(dst, len) == static_cast<int>(len);
  }

 private:
  HalFile file_;
  uint64_t size_ = 0;
};

}  // namespace vnp
