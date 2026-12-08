#pragma once
// SipSDMMCStorage: the files on the SD card of the SD_MMC pins (ESP32); in the emulator a directory of
// the computer (SD_MMC_ROOT, default the current directory).
//
//   SipSDMMCStorage storage;  // 1-bit mode, mounted at /sdcard
//   telephone.setStorage(storage);
//
// The pins of a board are set with setPins() (or board.configure(storage), see boards/): they are
// applied in begin(), before the card is mounted.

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

  /// The pins of the card: clk, cmd, d0 and, for the 4-bit mode (setMode1Bit(false)), d1..d3. Applied
  /// in begin(), before the card is mounted.
  void setPins(int clk, int cmd, int d0, int d1 = -1, int d2 = -1, int d3 = -1) {
    pins_[0] = clk;
    pins_[1] = cmd;
    pins_[2] = d0;
    pins_[3] = d1;
    pins_[4] = d2;
    pins_[5] = d3;
  }
  /// 1-bit mode (default) uses clk, cmd and d0 only; false: the 4-bit mode (faster, needs d1..d3)
  void setMode1Bit(bool mode1bit) { mode1bit_ = mode1bit; }

  /// Sets the pins (setPins()) and mounts the card
  bool begin() override {
    if (begun_) return true;
    if (pins_[0] >= 0) {
      const bool ok = mode1bit_ || pins_[3] < 0 ? SD_MMC.setPins(pins_[0], pins_[1], pins_[2])
                                : SD_MMC.setPins(pins_[0], pins_[1], pins_[2], pins_[3], pins_[4], pins_[5]);
      if (!ok) SIP_LOG_WARN("SipSDMMCStorage", "cannot set the SD_MMC pins");
    }
    begun_ = SD_MMC.begin(mountPoint_.c_str(), mode1bit_);
    if (!begun_) SIP_LOG_WARN("SipSDMMCStorage", "SD card not available");
    return begun_;
  }

  /// Closes the storage
  void end() override {
    if (begun_) SD_MMC.end();
    begun_ = false;
  }

 protected:
  std::string mountPoint_;
  bool mode1bit_;
  bool begun_ = false;
  int pins_[6] = {-1, -1, -1, -1, -1, -1};  // clk, cmd, d0..d3 (setPins()); -1: the default pins
};

}  // namespace tinysip
