#pragma once
// The board of the desktop: an SDL window (TinyGPU's LCDBoardDesktopSDL), used when IS_DESKTOP is set.
// Defines the object `board` (DesktopBoard) that the sketch passes to the App (the board of the
// include: boards/), with its audio (MiniAudio: the default sound devices of the computer). Needs
// tinysip_desktop_audio (CMake).

#include <TinyGPU/Boards/LCDBoardsSDL.h>

#include "AudioTools.h"  // first: the Arduino library discovery finds a library by its top level header
#if !__has_include("miniaudio.h")
#error \
    "boards/Desktop.h needs miniaudio.h: link the tinysip_desktop_audio CMake target"
#endif
#include "AudioTools/AudioLibs/MiniAudioStream.h"
#include "TinySIP/boards/SipBoard.h"

namespace tinysip {

/**
 * @brief The desktop: the audio is MiniAudio (the default sound devices of the computer, full duplex).
 * The SD card of SipSDMMCStorage is a directory of the computer (SD_MMC_ROOT), and SipSDStorage takes
 * the paths of the computer: there are no pins to set.
 */
class DesktopBoard : public tinygpu::LCDBoardDesktopSDL, public SipBoard {
 public:
  /// The window of width x height pixels
  DesktopBoard(int width, int height) : tinygpu::LCDBoardDesktopSDL(width, height) {}

  /// The speaker of the board (one stream for both)
  audio_tools::AudioStream& speaker() override { return audio_; }
  /// The microphone of the board (one stream for both)
  audio_tools::AudioStream& microphone() override { return audio_; }

  using SipBoard::configure;
  /// Nothing to set on the desktop: true
  bool configure(SipSDMMCStorage&) override { return true; }
  /// Nothing to set on the desktop: true
  bool configure(SipSDStorage&) override { return true; }

 protected:
  audio_tools::MiniAudioStream audio_;  // the microphone and the speaker
};

inline DesktopBoard board(240, 320);  // the window: portrait

}  // namespace tinysip