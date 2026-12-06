#pragma once
// The board TINYGPU_BOARD_HOSYOND_ESP32S3_28: a 2.8 inch ESP32-S3 display (touch).
// Defines the object `board` that the sketch passes to the App (the board of the include: boards/).

#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoards.h>
#include "AudioTools.h"
#include "AudioTools/AudioLibs/AudioBoardStream.h"
#include <SD_MMC.h>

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
 * @brief The display board, with the pins of its SD card.
 *
 * The 2.8 inch display of TinyGPU, whose begin() also sets the SD_MMC pins of
 * the board. It runs in app.begin(), before the telephone reads its settings
 * from the card: SD_MMC.setPins() fails once the card is mounted. (The codec's
 * sdmmc_active option is not used for this: it mounts the card in the audio's
 * begin(), which comes later, and its failing setPins() then fails the audio.)
 */
class HosyondBoard : public tinygpu::LCDBoardESP32S3_2_8Display {
 public:
	bool begin() override {
		if (!SD_MMC.setPins(HOSYOND_SD_MMC_SCK, HOSYOND_SD_MMC_CMD, HOSYOND_SD_MMC_D0, HOSYOND_SD_MMC_D1,
		                    HOSYOND_SD_MMC_D2, HOSYOND_SD_MMC_D3)) {
			SIP_LOG_WARN("HosyondBoard", "cannot set the SD_MMC pins: the SD card was mounted already");
		}
		return tinygpu::LCDBoardESP32S3_2_8Display::begin();
	}
};

inline HosyondBoard board;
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
		setVolume(0.7f);  // the codec's default is too loud
		auto cfg = defaultConfig(audio_tools::RXTX_MODE);
		cfg.copyFrom(audioInfo());
		// not cfg.sdmmc_active: the SD card is set up by the display board (HosyondBoard)
		// Board variants can route mono channels differently. Default keeps the
		// driver's standard route; override with -DTINYSIP_HOSYOND_CHANNEL_SELECT=
		// audio_tools::I2SChannelSelect::Left or ::Right if needed.
		cfg.channel_format = TINYSIP_HOSYOND_CHANNEL_SELECT;
		cfg.buffer_count = I2S_BUFFER_COUNT;  // the total buffer: buffer_count x buffer_size frames (see above)
		cfg.buffer_size = I2S_BUFFER_SIZE;
		return begin(cfg);
	}
};

// the ES8311 codec of the board (I2S, microphone and speaker): one stream for both directions
inline HosyondAudioStream audio;

} // namespace tinysip