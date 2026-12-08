#pragma once
// SipBoard: what TinySIP needs to know about a board besides its display: its speaker and microphone,
// and the pins of its SD card. Each board file (boards/) defines a class for its board, derived from the
// display of TinyGPU and from SipBoard, and the object `board`. The sketch takes the audio from the
// board and lets it set up the storage:
//
//   Telephone telephone(board.microphone(), board.speaker());
//   SipSDMMCStorage storage;     // or SipSDStorage: the same card on SPI
//   void setup() {
//     board.configure(storage);  // the pins of the board's card
//     telephone.setStorage(storage);
//   }
//
// configure() returns false when the board has no such card. A storage on the network (SMB, FTP)
// needs no pins: configure() does nothing and returns true.

#include <string.h>

#include "AudioTools.h"  // first: the Arduino library discovery finds a library by its top level header
#include "TinySIP/SipLogger.h"
#include "TinySIP/storage/SipSDMMCStorage.h"
#include "TinySIP/storage/SipSDStorage.h"

namespace tinysip {

/**
 * @brief The microphone of a board that has none: it gives silence (and the telephone sends it)
 */
class SipSilentMicrophone : public audio_tools::AudioStream {
 public:
  /// Nothing to start: always true
  bool begin() override { return true; }
  /// Always data: the silence is read at the pace of the telephone
  int available() override { return 1024; }
  /// Fills data with silence
  size_t readBytes(uint8_t* data, size_t len) override {
    memset(data, 0, len);
    return len;
  }
  /// Ignores what is written
  size_t write(const uint8_t*, size_t len) override { return len; }
};

/**
 * @brief The audio and the storage pins of a board
 */
class SipBoard {
 public:
  /// Destructor
  virtual ~SipBoard() = default;

  /// The speaker of the board
  virtual audio_tools::AudioStream& speaker() = 0;
  /// The microphone of the board: the same stream as the speaker on a codec with both, a silent stream
  /// on a board without one (see hasMicrophone())
  virtual audio_tools::AudioStream& microphone() = 0;
  /// False when microphone() is silent
  virtual bool hasMicrophone() { return true; }

  /// Sets the pins of the board's SD card on the SD_MMC interface; false when the board has none
  virtual bool configure(SipSDMMCStorage& storage) {
    (void)storage;
    SIP_LOG_WARN("SipBoard", "this board has no SD card on SD_MMC");
    return false;
  }

  /// Sets the SPI pins of the board's SD card; false when the board has none
  virtual bool configure(SipSDStorage& storage) {
    (void)storage;
    SIP_LOG_WARN("SipBoard", "this board has no SD card on SPI");
    return false;
  }

  /// Any other storage (SMB, FTP...): no pins to set
  bool configure(SipStorage& storage) {
    (void)storage;
    return true;
  }
};

}  // namespace tinysip
