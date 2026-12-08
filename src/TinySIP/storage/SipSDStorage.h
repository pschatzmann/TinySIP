#pragma once
// SipSDStorage: the files on an SD card on SPI (the SD library). In the emulator the paths are those of
// the computer.
//
//   SipSDStorage storage(SS);  // the chip select pin
//   telephone.setStorage(storage);
//
// Pins and SPI other than the default ones: begin SD in the sketch and pass a csPin of -1.

#include <SD.h>

#include "TinySIP/storage/SipStorage.h"

namespace tinysip {

/**
 * @brief SipStorage on an SD card on SPI
 */
class SipSDStorage : public SipStorage {
 public:
  /// csPin: the chip select of the card; -1: SD was begun by the sketch
  explicit SipSDStorage(int csPin = SS) : csPin_(csPin) {}

  bool begin() override {
    if (begun_ || csPin_ < 0) return true;
    begun_ = SD.begin(csPin_);
    if (!begun_) SIP_LOG_WARN("SipSDStorage", "SD card not available");
    return begun_;
  }

  /// The SD library takes FILE_READ and FILE_WRITE; FILE_WRITE appends on some boards, so an old file is
  /// removed first
  SipFile open(const char* path, const char* mode = "r") override {
    const bool write = mode != nullptr && mode[0] == 'w';
    if (write && SD.exists(path)) SD.remove(path);
    return SipFile::of(SD.open(path, write ? FILE_WRITE : FILE_READ));
  }

  bool exists(const char* path) override { return SD.exists(path); }
  bool remove(const char* path) override { return SD.remove(path); }
  bool mkdir(const char* path) override { return SD.mkdir(path); }
  bool rename(const char* from, const char* to) override {
    return renameSD(SD, from, to, detail::HasRename<decltype(SD)>());
  }

 protected:
  int csPin_;
  bool begun_ = false;

  template <typename T>
  bool renameSD(T& sd, const char* from, const char* to, std::true_type) { return sd.rename(from, to); }
  template <typename T>
  bool renameSD(T&, const char* from, const char* to, std::false_type) { return copyRename(from, to); }
};

}  // namespace tinysip
