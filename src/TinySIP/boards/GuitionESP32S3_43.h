#pragma once
// The board TINYGPU_BOARD_GUITION_ESP32S3_43: a 4.3 inch ESP32-S3 display (touch).
// Defines the object `board` that the sketch passes to the App (the board of the include: boards/).

#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoards.h>
#include "AudioTools.h"
#include "AudioTools/AudioLibs/I2SStream.h"

namespace tinysip {

inline tinygpu::LCDBoardGuitionESP32S3_4_3Display board;

/**
 * @brief Audio of the Guition ESP32-S3 board.
 *
 * The audio of the Guition ESP32-S3 board: a plain I2S output, with no codec
 * and no microphone on this board.  The pins of the board are set when begin()
 * runs.
 */
class GuitionI2SStream : public audio_tools::I2SStream {
 public:
  using audio_tools::I2SStream::begin;
  /// Starts the I2S interface.
  bool begin() override {
    auto cfg = defaultConfig(audio_tools::TX_MODE);
    cfg.copyFrom(audioInfo());  // the format the telephone asks for
    board.setI2SPins(cfg);
    return begin(cfg);
  }
};
// the speaker (the microphone input is not connected on this board)
inline GuitionI2SStream audio;

} // namespace tinysip