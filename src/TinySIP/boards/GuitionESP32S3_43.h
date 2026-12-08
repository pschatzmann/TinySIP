#pragma once
// The board TINYGPU_BOARD_GUITION_ESP32S3_43: a 4.3 inch ESP32-S3 display (touch).
// Defines the object `board` (GuitionESP32S3Board) that the sketch passes to the App (the board of the
// include: boards/), with its audio and the pins of its SD card.

#include "AudioTools.h"  // first: the Arduino library discovery finds a library by its top level header
#include <SPI.h>   // the display (TinyGPU)
#include <Wire.h>  // the touch (TinyGPU)
#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoards.h>
#include "TinySIP/boards/SipBoard.h"

namespace tinysip {

/**
 * @brief The Guition ESP32-S3 4.3 inch display (JC4827W543).
 *
 * Audio: a speaker on I2S (the NS4168 amplifier, no codec): begin() (app.begin()) starts it with the
 * pins of the board; the telephone begins it again with its format, and the pins stay. The board has
 * no microphone (microphone() is silent).
 * SD card: the TF card is on SPI (SCK 12, MISO 13, MOSI 11, CS 10, from the vendor's documentation;
 * not checked on a board). It has no SD_MMC card.
 */
class GuitionESP32S3Board : public tinygpu::LCDBoardGuitionESP32S3_4_3Display, public SipBoard {
 public:
  /// Starts the display and the touch, then the I2S output
  bool begin() override {
    if (!tinygpu::LCDBoardGuitionESP32S3_4_3Display::begin()) return false;
    auto cfg = speaker_.defaultConfig(audio_tools::TX_MODE);
    cfg.copyFrom(audio_tools::AudioInfo(8000, 1, 16));  // the telephone's format
    setI2SPins(cfg);
    if (!speaker_.begin(cfg)) SIP_LOG_WARN("GuitionESP32S3Board", "the I2S output did not start");
    return true;
  }

  /// The speaker of the board (I2S)
  audio_tools::AudioStream& speaker() override { return speaker_; }
  /// The microphone: silent (the board has none)
  audio_tools::AudioStream& microphone() override { return microphone_; }
  /// False: the board has no microphone (microphone() is silent)
  bool hasMicrophone() override { return false; }

  using SipBoard::configure;
  /// Sets the SPI pins of the board's card
  bool configure(SipSDStorage& storage) override {
    storage.setPins(12, 13, 11, 10);
    return true;
  }

 protected:
  audio_tools::I2SStream speaker_;
  SipSilentMicrophone microphone_;
};

inline GuitionESP32S3Board board;

}  // namespace tinysip
