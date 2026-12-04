#pragma once
// The board TINYGPU_BOARD_HOSYOND_ESP32S3_28: a 2.8 inch ESP32-S3 display (touch).
// Defines the object `board` that the sketch passes to the App (the board of the include: boards/).

#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoards.h>
#include "AudioTools.h"
#include "AudioTools/AudioLibs/AudioBoardStream.h"

#ifndef TINYSIP_HOSYOND_CHANNEL_SELECT
#define TINYSIP_HOSYOND_CHANNEL_SELECT audio_tools::I2SChannelSelect::Default
#endif

namespace tinysip {

inline tinygpu::LCDBoardESP32S3_2_8Display board;
/**
 * @brief Audio of the Hosyond ESP32-S3 board.
 *
 * The board has one ES8311 codec for both directions. We force RX/TX mode so
 * microphone capture is enabled during SIP calls.
 */
class HosyondAudioStream : public audio_tools::AudioBoardStream {
 public:
	HosyondAudioStream() : audio_tools::AudioBoardStream(audio_driver::ESP32S3HosyondDisplay) {}
	using audio_tools::AudioBoardStream::begin;
	bool begin() override {
		auto cfg = defaultConfig(audio_tools::RXTX_MODE);
		cfg.copyFrom(audioInfo());
		// Board variants can route mono channels differently. Default keeps the
		// driver's standard route; override with -DTINYSIP_HOSYOND_CHANNEL_SELECT=
		// audio_tools::I2SChannelSelect::Left or ::Right if needed.
		cfg.channel_format = TINYSIP_HOSYOND_CHANNEL_SELECT;
		return begin(cfg);
	}
};

// the ES8311 codec of the board (I2S, microphone and speaker): one stream for both directions
inline HosyondAudioStream audio;

} // namespace tinysip