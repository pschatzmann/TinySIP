#pragma once
// The board TINYGPU_BOARD_GUITION_ESP32P4_43: a 4.3 inch ESP32-P4 display (touch). The class name of
// TinyGPU says H4: the chip is an ESP32-P4 (see TinyGPU).
// Defines the object `board` (GuitionESP32P4Board) that the sketch passes to the App (the board of the
// include: boards/), with its audio and the pins of its SD card.

#include "AudioTools.h"  // first: the Arduino library discovery finds a library by its top level header
#include <SPI.h>   // the display (TinyGPU)
#include <Wire.h>  // the touch (TinyGPU)
#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoards.h>
#include "AudioTools/AudioLibs/AudioBoardStream.h"
#include "TinySIP/boards/SipBoard.h"

namespace tinysip {

/**
 * @brief The Guition ESP32-P4 4.3 inch display (JC4880P443C).
 *
 * Audio: the ES8311 codec, one stream for the speaker and the microphone. The codec has no pins of
 * its own: begin() (app.begin()) starts it with the I2S pins of the board and switches the amplifier
 * on; the telephone begins it again with its format, and the pins stay.
 * SD card: the TF card is on SD_MMC (CLK 43, CMD 44, D0..D3 39..42, the pins of TinyGPU), or on SPI
 * with the same pins (SCK 43, MISO 39, MOSI 44, CS 42: as the ESP32-P4 board of Waveshare in
 * arduino-audio-driver).
 */
class GuitionESP32P4Board : public tinygpu::LCDBoardGuitionESP32H4_4_3Display, public SipBoard {
 public:
  /// The board with its ES8311 codec
  GuitionESP32P4Board() : audio_(audio_driver::GenericES8311) {}

  /// Starts the display and the touch, then the codec and the amplifier
  bool begin() override {
    if (!tinygpu::LCDBoardGuitionESP32H4_4_3Display::begin()) return false;
    auto cfg = audio_.defaultConfig(audio_tools::RXTX_MODE);
    cfg.copyFrom(audio_tools::AudioInfo(8000, 1, 16));  // the telephone's format
    setI2SPins(cfg);
    const bool started = audio_.begin(cfg);
    if (!started) SIP_LOG_WARN("GuitionESP32P4Board", "the codec did not start");
    setAmplifierActive(started);
    return true;
  }

  /// The speaker of the board (one stream for both)
  audio_tools::AudioStream& speaker() override { return audio_; }
  /// The microphone of the board (one stream for both)
  audio_tools::AudioStream& microphone() override { return audio_; }

  using SipBoard::configure;
  /// Sets the SD_MMC pins of the board's card
  bool configure(SipSDMMCStorage& storage) override {
    storage.setPins(43, 44, 39, 40, 41, 42);
    return true;
  }
  /// Sets the SPI pins of the board's card
  bool configure(SipSDStorage& storage) override {
    storage.setPins(43, 39, 44, 42);
    return true;
  }

 protected:
  audio_tools::AudioBoardStream audio_;  // the ES8311: speaker and microphone
};

inline GuitionESP32P4Board board;

}  // namespace tinysip
