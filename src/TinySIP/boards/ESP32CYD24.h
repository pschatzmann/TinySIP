#pragma once
// The board TINYGPU_BOARD_ESP32_CYD_24: the 2.4 inch ESP32 "cheap yellow display" (touch).
// Defines the object `board` (ESP32CYD24Board) that the sketch passes to the App (the board of the
// include: boards/), with its audio and the pins of its SD card.

#include "AudioTools.h"  // first: the Arduino library discovery finds a library by its top level header
#include <SPI.h>   // the display (TinyGPU)
#include <Wire.h>  // the touch (TinyGPU)
#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoards.h>
#include "AudioTools/CoreAudio/AnalogAudioStream.h"
#include "TinySIP/boards/SipBoard.h"

namespace tinysip {

/**
 * @brief The 2.4 inch "cheap yellow display" (ESP32-2432S028R).
 *
 * Audio: the internal DAC (speaker) and ADC (microphone) of the ESP32, one stream for both directions.
 * The board has no microphone of its own: one can be connected to the ADC.
 * SD card: the TF card is on SPI (SCK 18, MISO 19, MOSI 23, CS 5, the VSPI pins of the vendor's
 * documentation; not checked on a board), on a bus of its own (the display uses the default SPI bus).
 * It has no SD_MMC card.
 */
class ESP32CYD24Board : public tinygpu::LCDBoardGuitionESP32_LVGL_2_4Display, public SipBoard {
 public:
  /// The speaker of the board (one stream for both)
  audio_tools::AudioStream& speaker() override { return audio_; }
  /// The microphone of the board (one stream for both)
  audio_tools::AudioStream& microphone() override { return audio_; }

  using SipBoard::configure;
  /// Sets the SPI pins of the board's card
  bool configure(SipSDStorage& storage) override {
    storage.setPins(18, 19, 23, 5);
    return true;
  }

 protected:
  audio_tools::AnalogAudioStream audio_;
};

inline ESP32CYD24Board board;

}  // namespace tinysip
