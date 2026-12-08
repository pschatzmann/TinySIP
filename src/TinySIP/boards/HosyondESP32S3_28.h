#pragma once
// The board TINYGPU_BOARD_HOSYOND_ESP32S3_28: a 2.8 inch ESP32-S3 display (touch).
// Defines the object `board` (HosyondBoard) that the sketch passes to the App (the board of the include:
// boards/), with its audio and the pins of its SD card.

#include "AudioTools.h"  // first: the Arduino library discovery finds a library by its top level header
#include <SPI.h>   // the display (TinyGPU)
#include <Wire.h>  // the touch (TinyGPU)
#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoards.h>
#include "AudioTools/AudioLibs/AudioBoardStream.h"
#include "TinySIP/boards/SipBoard.h"

#ifndef TINYSIP_HOSYOND_CHANNEL_SELECT
#define TINYSIP_HOSYOND_CHANNEL_SELECT audio_tools::I2SChannelSelect::Default
#endif

// The I2S DMA buffers of the codec are I2S_BUFFER_COUNT buffers of I2S_BUFFER_SIZE frames for each
// direction (the defines of arduino-audio-tools). During a call the speaker's
// buffers are full (the jitter buffer writes at the pace of the clock), so they are the delay of the
// audio: 6 x 512 frames are 384 ms at 8 kHz, 6 x 128 frames 96 ms. They must outlast the longest
// loop(), else the speaker runs dry for a moment. The defaults of TinySIP are in SipConfig.h (6 x 128).

namespace tinysip {

/**
 * @brief The Hosyond 2.8 inch ESP32-S3 display.
 *
 * Audio: the ES8311 codec, one stream for the speaker and the microphone. begin() (app.begin()) starts it
 * with the settings of the board (RX/TX, the I2S buffers, the volume); the telephone begins it again
 * with its format, and the settings stay.
 * SD card: the TF card is on SD_MMC (the pins of arduino-audio-driver: CLK 38, CMD 40, D0 39,
 * D1 41, D2 48, D3 47), or on SPI with the same pins (SCK 38, MISO 39, MOSI 40, CS 47). The storage
 * sets the pins in its begin(), before it mounts the card (SD_MMC.setPins() fails afterwards). (The
 * codec's sdmmc_active option is not used: it mounts the card in the audio's begin().)
 */
class HosyondBoard : public tinygpu::LCDBoardESP32S3_2_8Display, public SipBoard {
 public:
  /// The board with its ES8311 codec
  HosyondBoard() : audio_(audio_driver::ESP32S3HosyondDisplay) {}

  /// Starts the display and the touch, then the codec
  bool begin() override {
    if (!tinygpu::LCDBoardESP32S3_2_8Display::begin()) return false;
    audio_.setVolume(0.7f);  // the codec's default is too loud
    auto cfg = audio_.defaultConfig(audio_tools::RXTX_MODE);  // the microphone too
    cfg.copyFrom(audio_tools::AudioInfo(8000, 1, 16));  // the telephone's format
    // Board variants can route mono channels differently. Default keeps the driver's standard route;
    // override with -DTINYSIP_HOSYOND_CHANNEL_SELECT=audio_tools::I2SChannelSelect::Left or ::Right.
    cfg.channel_format = TINYSIP_HOSYOND_CHANNEL_SELECT;
    cfg.buffer_count = I2S_BUFFER_COUNT;  // the total buffer: buffer_count x buffer_size frames (see above)
    cfg.buffer_size = I2S_BUFFER_SIZE;
    if (!audio_.begin(cfg)) SIP_LOG_WARN("HosyondBoard", "the codec did not start");
    return true;
  }

  /// The speaker of the board (one stream for both)
  audio_tools::AudioStream& speaker() override { return audio_; }
  /// The microphone of the board (one stream for both)
  audio_tools::AudioStream& microphone() override { return audio_; }

  using SipBoard::configure;
  /// Sets the SD_MMC pins of the board's card
  bool configure(SipSDMMCStorage& storage) override {
    storage.setPins(HOSYOND_SD_MMC_SCK, HOSYOND_SD_MMC_CMD, HOSYOND_SD_MMC_D0, HOSYOND_SD_MMC_D1,
                    HOSYOND_SD_MMC_D2, HOSYOND_SD_MMC_D3);
    return true;
  }
  /// Sets the SPI pins of the board's card
  bool configure(SipSDStorage& storage) override {
    storage.setPins(HOSYOND_SD_MMC_SCK, HOSYOND_SD_MMC_D0, HOSYOND_SD_MMC_CMD, HOSYOND_SD_CS);
    return true;
  }

 protected:
  audio_tools::AudioBoardStream audio_;  // the ES8311: speaker and microphone
};

inline HosyondBoard board;

} // namespace tinysip
