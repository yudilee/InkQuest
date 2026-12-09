// HalSource2.h - byte source for .vnpack v2 backed by a file on the SD card.
//
// The pack is never loaded into RAM: the VM asks for a handful of bytes at a
// time and each request becomes a seek+read. A 7 MB story therefore costs the
// same RAM as a 700 KB one, which is the only way this fits in 380 KB.
#pragma once

#include <HalStorage.h>

#include <cstdint>
#include <string>

#include "VnPack2.h"

namespace vnp2 {

class HalSource2 final : public Source {
 public:
  ~HalSource2() override { file_.close(); }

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

}  // namespace vnp2
