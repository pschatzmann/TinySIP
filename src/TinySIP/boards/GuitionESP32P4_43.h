#pragma once
// The board TINYGPU_BOARD_GUITION_ESP32P4_43: a 4.3 inch ESP32-P4 display (touch).
// The class name says H4: the chip is an ESP32-P4 (see TinyGPU); begin() sets the SD_MMC pins.
// Defines the object `board` that the sketch passes to the App (the board of the include: boards/).

#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoards.h>
#include "AudioTools.h"
#include "AudioTools/AudioLibs/AudioBoardStream.h"

namespace tinysip {


inline tinygpu::LCDBoardGuitionESP32H4_4_3Display board;
/**
 * @brief Audio of the Guition ESP32-P4 board.
 *
 * The audio of the Guition ESP32-P4 board: the ES8311 codec, with its
 * microphone and speaker on one I2S stream.  The codec has no pins of its own,
 * so the I2S pins of the board are set when begin() runs, and then the
 * amplifier is switched on.
 */
class GuitionP4AudioStream : public audio_tools::AudioBoardStream {
 public:
  /// Creates the stream on the board's codec.
  GuitionP4AudioStream() : audio_tools::AudioBoardStream(audio_driver::GenericES8311) {}
  using audio_tools::AudioBoardStream::begin;
  /// Starts the codec.
  bool begin() override {
    auto cfg = defaultConfig(audio_tools::RXTX_MODE);
    cfg.copyFrom(audioInfo());  // the format the telephone asks for
    board.setI2SPins(cfg);
    const bool started = begin(cfg);
    board.setAmplifierActive(started);
    return started;
  }
};
inline GuitionP4AudioStream audio;

} // namespace tinysip
