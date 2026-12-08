#pragma once
// SipSDMMCStorage: the files on the SD card of the SD_MMC pins (ESP32); in the emulator a directory of
// the computer (SD_MMC_ROOT, default the current directory).
//
//   SipSDMMCStorage storage;  // 1-bit mode, mounted at /sdcard
//   telephone.setStorage(storage);
//
// Pins other than the default ones are set with SD_MMC.setPins() before begin().

#include <SD_MMC.h>

#include <string>

#include "TinySIP/storage/SipStorage.h"

namespace tinysip {

/**
 * @brief SipStorage on the SD card of the SD_MMC interface
 */
class SipSDMMCStorage : public SipFSStorage<decltype(SD_MMC)> {
 public:
  explicit SipSDMMCStorage(const char* mountPoint = "/sdcard", bool mode1bit = true)
      : SipFSStorage<decltype(SD_MMC)>(SD_MMC), mountPoint_(mountPoint), mode1bit_(mode1bit) {}

  bool begin() override {
    if (begun_) return true;
    begun_ = SD_MMC.begin(mountPoint_.c_str(), mode1bit_);
    if (!begun_) SIP_LOG_WARN("SipSDMMCStorage", "SD card not available");
    return begun_;
  }

  void end() override {
    if (begun_) SD_MMC.end();
    begun_ = false;
  }

 protected:
  std::string mountPoint_;
  bool mode1bit_;
  bool begun_ = false;
};

}  // namespace tinysip
