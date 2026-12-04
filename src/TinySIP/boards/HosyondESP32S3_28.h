#pragma once
// The board TINYGPU_BOARD_HOSYOND_ESP32S3_28: a 2.8 inch ESP32-S3 display (touch).
// Defines the object `board` that the sketch passes to the App (the board of the include: boards/).

#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoards.h>
#include "AudioTools.h"
#include "AudioTools/AudioLibs/AudioBoardStream.h"

namespace tinysip {

inline tinygpu::LCDBoardESP32S3_2_8Display board;
// the ES8311 codec of the board (I2S, microphone and speaker): one stream for both directions
inline audio_tools::AudioBoardStream audio(audio_driver::ESP32S3HosyondDisplay);

} // namespace tinysip