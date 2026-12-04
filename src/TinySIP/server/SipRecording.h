#pragma once
// Decodes the recording of the auto reply: a WAV, MP3 or AAC file. The decoder is the Helix
// decoder of arduino-audio-tools (DecoderHelix), and the result is converted to what the server
// plays as G.711: 8 kHz, 16 bit, mono. Needs arduino-audio-tools with codec-helix on the include
// path; without them decode() fails with a message and the recording is not used.
//
// The decoder output goes straight into the converters (no copy of the decoded audio is kept),
// so the 30 s limit applies to the converted audio, whatever the rate and channel count of the
// file.

#include <stddef.h>
#include <Arduino.h>
#include <stdint.h>

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "TinySIP/SipRtp.h"

#if defined(TINYSIP_HAS_AUDIOTOOLS) && __has_include("AudioTools/AudioCodecs/CodecHelix.h") && \
    __has_include("MP3DecoderHelix.h")
#define TINYSIP_HAS_HELIX 1
#include "AudioTools/AudioCodecs/AudioEncoded.h"
#include "AudioTools/AudioCodecs/CodecHelix.h"
#include "AudioTools/CoreAudio/AudioStreamsConverter.h"
#include "AudioTools/CoreAudio/ResampleStream.h"
#endif

namespace tinysip {

/**
 * @brief Decodes the auto reply recording to 8 kHz.
 *
 * Decodes the recording of the auto reply (WAV, MP3 or AAC) to 8 kHz mono PCM.
 * The MP3 and AAC decoding uses codec-helix; the resampling and the channel
 * mixing come from arduino-audio-tools.
 */
class SipRecording {
 public:
  /// The rate the server plays the recording at (G.711)
  static constexpr uint32_t RATE = 8000;
  /// Longest recording kept (30 s at 8 kHz)
  static constexpr size_t MAX_SAMPLES = 240000;
  /// Largest file accepted: the file is read into memory
  static constexpr size_t MAX_FILE_BYTES = 8u * 1024u * 1024u;

  /// True if the decoder is compiled in (arduino-audio-tools with the Helix decoder)
  static constexpr bool available() {
#if TINYSIP_HAS_HELIX
    return true;
#else
    return false;
#endif
  }

  /// Decodes a WAV, MP3 or AAC file into 8 kHz mono PCM. On failure returns false, pcm is empty
  /// and error says why.
  static bool decode(const uint8_t* data, size_t len, std::vector<int16_t>& pcm, String& error) {
    pcm.clear();
    if (len > MAX_FILE_BYTES) {
      error = "the file is larger than 8 MB";
      return false;
    }
#if TINYSIP_HAS_HELIX
    using namespace audio_tools;
    PcmBuffer sink(pcm, MAX_SAMPLES);
    Converter converter(sink);
    DecoderHelix helix;
    EncodedAudioStream decoder(static_cast<Print*>(&converter), &helix);
    decoder.begin();
    bool ok = true;
    // the input in chunks: the format is known once the header is decoded
    for (size_t pos = 0; ok && pos < len; pos += kChunk) {
      decoder.write(data + pos, std::min(kChunk, len - pos));
      ok = converter.start(decoder.audioInfo(), error);
    }
    if (ok) {
      decoder.flush();
      ok = converter.start(decoder.audioInfo(), error);
    }
    if (ok && !converter.isStarted()) {
      error = "not a WAV, MP3 or AAC file, or it has no audio";
      ok = false;
    }
    if (ok) converter.finish();
    decoder.end();
    if (ok && pcm.empty()) {
      error = "no audio in the file";
      ok = false;
    }
    if (!ok) pcm.clear();
    return ok;
#else
    (void)data;
    error = "no decoder: needs arduino-audio-tools with codec-helix";
    return false;
#endif
  }

 private:
#if TINYSIP_HAS_HELIX
  static constexpr size_t kChunk = 4096;
  // Audio before the format is known is held here; a longer wait means it is not audio
  static constexpr size_t kMaxPending = 1024u * 1024u;

  /**
   * @brief Collects 16 bit samples into a vector.
   *
   * A Print that collects 16 bit little endian samples into a vector, up to a
   * maximum number of samples.
   */
  class PcmBuffer : public Print {
   public:
    /// Collects into pcm, at most max samples.
    PcmBuffer(std::vector<int16_t>& pcm, size_t max) : pcm_(pcm), max_(max) {}
    /// Appends one byte.
    size_t write(uint8_t b) override { return write(&b, 1); }
    /// Appends len bytes, two per sample.
    size_t write(const uint8_t* data, size_t len) override {
      for (size_t i = 0; i < len; i++) {
        if (!haveLow_) {
          low_ = data[i];
          haveLow_ = true;
        } else {
          haveLow_ = false;
          if (pcm_.size() < max_) {
            pcm_.push_back(static_cast<int16_t>(static_cast<uint16_t>(low_ | (data[i] << 8))));
          }
        }
      }
      return len;
    }

   private:
    std::vector<int16_t>& pcm_;
    size_t max_;
    uint8_t low_ = 0;
    bool haveLow_ = false;
  };

  /**
   * @brief Converters to 8 kHz mono.
   *
   * The converters that turn the decoded audio into 8 kHz mono: the resampler
   * feeds the channel converter, which writes to the output.  They are built
   * once the format of the file is known.
   */
  struct Chain {
    ResampleStream resample;
    ChannelFormatConverterStream mono;
    /// Chains the resampler and the mono converter into out.
    explicit Chain(Print& out) : resample(out), mono(static_cast<Print&>(resample)) {}
  };

  /**
   * @brief Holds decoded audio until the format is known.
   *
   * Receives the decoded audio.  The format is not known until the decoder
   * starts, so the audio is held until start() builds the chain, and then it is
   * passed on.
   */
  class Converter : public Print {
   public:
    /// Passes the audio on to out.
    explicit Converter(Print& out) : out_(out) {}

    /// Appends one byte.
    size_t write(uint8_t b) override { return write(&b, 1); }
    /// Appends len bytes.
    size_t write(const uint8_t* data, size_t len) override {
      if (chain_) {
        chain_->mono.write(data, len);
      } else if (pending_.size() + len <= kMaxPending) {
        pending_.insert(pending_.end(), data, data + len);
      } else {
        overflow_ = true;
      }
      return len;
    }

    /// Builds the converters once the format is known (sample_rate is not 0), then passes on the
    /// held audio. Returns false, with error, if the format cannot be converted.
    bool start(const AudioInfo& decoded, String& error) {
      if (chain_) return true;
      if (overflow_) {
        error = "not a WAV, MP3 or AAC file: no format found";
        return false;
      }
      if (decoded.sample_rate == 0) return true;
      AudioInfo info = decoded;
      info.bits_per_sample = 16;  // the Helix decoder delivers 16 bit samples
      std::unique_ptr<Chain> chain(new Chain(out_));
      if (!chain->resample.begin(AudioInfo(info.sample_rate, 1, 16), static_cast<int>(RATE))) {
        error = "cannot convert the sample rate";
        return false;
      }
      if (!chain->mono.begin(info, 1)) {
        error = "cannot convert the channels";
        return false;
      }
      chain_ = std::move(chain);
      chain_->mono.write(pending_.data(), pending_.size());
      pending_.clear();
      pending_.shrink_to_fit();
      return true;
    }

    /// True once the converters are built.
    bool isStarted() const { return chain_ != nullptr; }

    /// Flushes the converters at the end of the file
    void finish() {
      if (!chain_) return;
      chain_->mono.flush();
      chain_->resample.flush();
    }

   private:
    Print& out_;
    std::unique_ptr<Chain> chain_;
    std::vector<uint8_t> pending_;
    bool overflow_ = false;
  };
#endif
};

}  // namespace tinysip
