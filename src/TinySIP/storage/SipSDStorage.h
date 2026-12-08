#pragma once
// SipSDStorage: the files on an SD card on SPI (the SD library). In the emulator the paths are those of
// the computer.
//
//   SipSDStorage storage(SS);  // the chip select pin
//   telephone.setStorage(storage);
//
// The pins of a board are set with setPins() (or board.configure(storage), see boards/): on the ESP32
// the card then has its own SPI bus (HSPI), so a display on the default SPI bus keeps its pins. Or
// begin SD in the sketch and pass a csPin of -1.

#include <SD.h>
#include <SPI.h>

#include "TinySIP/storage/SipStorage.h"

namespace tinysip {

/**
 * @brief SipStorage on an SD card on SPI
 */
class SipSDStorage : public SipStorage {
 public:
  /// csPin: the chip select of the card; -1: SD was begun by the sketch
  explicit SipSDStorage(int csPin = SS) : csPin_(csPin) {}

  /// The SPI pins of the card: applied in begin(), on a SPI bus of its own (ESP32)
  void setPins(int sck, int miso, int mosi, int cs) {
    sck_ = sck;
    miso_ = miso;
    mosi_ = mosi;
    csPin_ = cs;
  }
  /// The clock of the SPI bus in Hz (default 4 MHz)
  void setFrequency(uint32_t hz) { frequency_ = hz; }

  /// Starts the SPI bus with the pins (setPins()) and mounts the card
  bool begin() override {
    if (begun_ || csPin_ < 0) return true;
#if defined(ESP32)
    if (sck_ >= 0) {
      spi_.begin(sck_, miso_, mosi_, csPin_);
      begun_ = SD.begin(csPin_, spi_, frequency_);
    } else {
      begun_ = SD.begin(csPin_, SPI, frequency_);
    }
#else
    begun_ = SD.begin(csPin_);
#endif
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

  /// True when the file (or folder) exists
  bool exists(const char* path) override { return SD.exists(path); }
  /// Removes a file
  bool remove(const char* path) override { return SD.remove(path); }
  /// Makes a folder (one level)
  bool mkdir(const char* path) override { return SD.mkdir(path); }
  /// Renames a file (to must not exist)
  bool rename(const char* from, const char* to) override {
    return renameSD(SD, from, to, detail::HasRename<decltype(SD)>());
  }

 protected:
  int csPin_;
  int sck_ = -1, miso_ = -1, mosi_ = -1;  // setPins(); -1: the default SPI bus
  uint32_t frequency_ = 4000000;
  bool begun_ = false;
#if defined(ESP32)
  SPIClass spi_{HSPI};  // the bus of the card when its pins are set
#endif

  template <typename T>
  bool renameSD(T& sd, const char* from, const char* to, std::true_type) { return sd.rename(from, to); }
  template <typename T>
  bool renameSD(T&, const char* from, const char* to, std::false_type) { return copyRename(from, to); }
};

}  // namespace tinysip
