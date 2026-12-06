#pragma once
// Echo cancellation for a call: removes the far end's voice, as it comes back from the speaker into the
// microphone, before the microphone's audio is sent. It uses the MDF canceller of arduino-audio-tools
// (MDFEchoCancellation, the speexdsp algorithm), which learns the echo path while the call runs.
//
// The canceller works on blocks of 128 samples (8 kHz) or 256 samples (16 kHz), the size of its FFT;
// a call has frames of 20 ms. This class collects the samples into blocks, so the microphone's audio
// is 16 ms later than without it. The filter covers TINYSIP_ECHO_TAIL_MS (128) ms of echo: the delay of
// the speaker's and the microphone's buffers and the room.
//
// What went to the speaker is the reference (played()); the microphone's audio is filtered with it
// (process()). Both are called at the pace of the audio, so the reference and the echo stay aligned.

#include "TinySIP/SipConfig.h"

#if TINYSIP_HAS_AUDIOTOOLS && TINYSIP_USE_ECHO_CANCELLATION

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "AudioTools/AEC/MDFEchoCancellation.h"
#include "AudioTools/FFT/AudioRealFFT.h"

namespace tinysip {

/**
 * @brief Removes the echo of the speaker from the microphone's audio (arduino-audio-tools MDF).
 */
class SipEchoCanceller {
 public:
  static constexpr uint32_t kTailMs = TINYSIP_ECHO_TAIL_MS;  // the echo the filter covers
  static constexpr size_t kMaxBlock = 256;  // 16 ms at 16 kHz

  ~SipEchoCanceller() { end(); }

  /// Starts for a call with the sample rate 8000 or 16000; false when the memory is missing
  bool begin(uint32_t sampleRate) {
    end();
    block_ = sampleRate >= 16000 ? 256 : 128;
    fft_ = new audio_tools::AudioRealFFT();
    if (!fft_) return false;
    auto cfg = fft_->defaultConfig(audio_tools::RXTX_MODE);
    cfg.length = static_cast<int>(block_);
    cfg.channels = 1;
    cfg.bits_per_sample = 16;
    cfg.sample_rate = static_cast<int>(sampleRate);
    if (!fft_->begin(cfg)) {
      end();
      return false;
    }
    const int tail = static_cast<int>(sampleRate * kTailMs / 1000);
    mdf_ = new audio_tools::MDFEchoCancellation<int16_t>(tail, *fft_);
    if (!mdf_) {
      end();
      return false;
    }
    mdf_->reset();  // creates its state: setSamplingRate() needs it
    if (!mdf_->getState()) {
      end();
      return false;
    }
    mdf_->setSamplingRate(static_cast<int>(sampleRate));
    refCount_ = 0;
    inFill_ = 0;
    // one block of silence: process() always has the samples it was given
    outCount_ = block_;
    memset(out_, 0, sizeof(int16_t) * block_);
    outPos_ = 0;
    return true;
  }

  /// Frees the canceller
  void end() {
    delete mdf_;
    mdf_ = nullptr;
    delete fft_;
    fft_ = nullptr;
  }

  /// True after begin() worked
  bool isActive() const { return mdf_ != nullptr; }

  /// The audio that went to the speaker
  void played(const int16_t* s, size_t n) {
    if (!mdf_) return;
    for (size_t i = 0; i < n; i++) {
      if (refCount_ == kRefSize) {  // the microphone is behind: the oldest is dropped
        refStart_ = (refStart_ + 1) % kRefSize;
        refCount_--;
      }
      ref_[(refStart_ + refCount_) % kRefSize] = s[i];
      refCount_++;
    }
  }

  /// Filters the microphone's audio in place (the result is one block later)
  void process(int16_t* s, size_t n) {
    if (!mdf_) return;
    for (size_t i = 0; i < n; i++) {
      in_[inFill_++] = s[i];
      if (inFill_ == block_) {
        runBlock();
        inFill_ = 0;
      }
      s[i] = pop();
    }
  }

 private:
  static constexpr size_t kRefSize = 4 * kMaxBlock;
  static constexpr size_t kOutSize = 2 * kMaxBlock;

  audio_tools::AudioRealFFT* fft_ = nullptr;
  audio_tools::MDFEchoCancellation<int16_t>* mdf_ = nullptr;
  size_t block_ = 128;
  int16_t ref_[kRefSize];
  size_t refStart_ = 0;
  size_t refCount_ = 0;
  int16_t in_[kMaxBlock];
  size_t inFill_ = 0;
  int16_t out_[kOutSize];
  size_t outPos_ = 0;
  size_t outCount_ = 0;

  void runBlock() {
    int16_t play[kMaxBlock];
    for (size_t i = 0; i < block_; i++) {  // silence where nothing was played
      if (refCount_ > 0) {
        play[i] = ref_[refStart_];
        refStart_ = (refStart_ + 1) % kRefSize;
        refCount_--;
      } else {
        play[i] = 0;
      }
    }
    int16_t clean[kMaxBlock];
    mdf_->cancel(in_, play, clean);
    for (size_t i = 0; i < block_; i++) out_[(outPos_ + outCount_ + i) % kOutSize] = clean[i];
    outCount_ += block_;
  }

  int16_t pop() {
    if (outCount_ == 0) return 0;
    const int16_t v = out_[outPos_];
    outPos_ = (outPos_ + 1) % kOutSize;
    outCount_--;
    return v;
  }
};

}  // namespace tinysip

#endif
