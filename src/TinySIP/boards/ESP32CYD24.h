#pragma once
// The board TINYGPU_BOARD_ESP32_CYD_24: the 2.4 inch ESP32 "cheap yellow display" (touch).
// Defines the object `board` that the sketch passes to the App (the board of the include: boards/).

#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoards.h>
#include "AudioTools.h"
#include "AudioTools/CoreAudio/AnalogAudioStream.h"

namespace tinysip {

inline tinygpu::LCDBoardGuitionESP32_LVGL_2_4Display board;
// the internal DAC (speaker) and ADC (microphone) of the ESP32: one stream for both directions
inline audio_tools::AnalogAudioStream audio;

}  // namespace tinysip