#pragma once
// The board of the desktop: an SDL window (TinyGPU's LCDBoardDesktopSDL), used
// when IS_DESKTOP is set. Defines the object `board` that the sketch passes to
// the App (the board of the include: boards/), and the audio `audio`
// (MiniAudio: the default sound output of the computer). Needs
// tinysip_desktop_audio (CMake).

#include <TinyGPU/Boards/LCDBoardsSDL.h>

#include "AudioTools.h"  // first: the Arduino library discovery finds a library by its top level header
#if !__has_include("miniaudio.h")
#error \
    "boards/Desktop.h needs miniaudio.h: link the tinysip_desktop_audio CMake target"
#endif
#include "AudioTools/AudioLibs/MiniAudioStream.h"

namespace tinysip {

inline tinygpu::LCDBoardDesktopSDL board(240, 320);  // the window: portrait

inline audio_tools::MiniAudioStream
    audio;  // the microphone and the speaker (full duplex)

}  // namespace tinysip