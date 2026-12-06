#pragma once
// Echo cancellation for a call: removes the far end's voice, as it comes back from the speaker into the
// microphone, before the microphone's audio is sent. It uses the MDF canceller of arduino-audio-tools
// (MDFEchoCancellation, the speexdsp algorithm), which learns the echo path while the call runs.
//
// What went to the speaker is the reference (played()); the microphone's audio is filtered with it
// (process()). Both are called at the pace of the audio.
//
// The echo comes late: the audio waits in the speaker's and the microphone's buffers (the I2S DMA
// buffers, I2S_BUFFER_COUNT x I2S_BUFFER_SIZE: 136 ms at 8 kHz on the Hosyond ESP32-S3 board with
// 6 x 128 frames; tests/device/EchoMeasure measures it), then comes the room. The filter covers
// TINYSIP_ECHO_TAIL_MS (128 ms); longer would cost too much. So the delay is measured while the call
// runs: the loudness of the reference and of the microphone (in steps of 4 ms) are compared at delays
// up to TINYSIP_ECHO_MAX_DELAY_MS, once a second, and the reference is given to the filter that much
// later. When the delay changes, the filter starts learning again.
//
// The canceller works on blocks of 128 samples (8 kHz) or 256 samples (16 kHz), the size of its FFT; a
// call has frames of 20 ms. This class collects the samples into blocks, so the microphone's audio is
// 16 ms later than without it.

#include "TinySIP/SipConfig.h"

#if TINYSIP_HAS_AUDIOTOOLS && TINYSIP_USE_ECHO_CANCELLATION

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "AudioTools/AEC/MDFEchoCancellation.h"
#include "AudioTools/FFT/AudioRealFFT.h"

namespace tinysip {

/**
 * @brief Removes the echo of the speaker from the microphone's audio (arduino-audio-tools MDF), after
 * finding how late it comes.
 */
class SipEchoCanceller {
 public:
  static constexpr uint32_t kTailMs = TINYSIP_ECHO_TAIL_MS;  // the echo the filter covers
  static constexpr uint32_t kMaxDelayMs = TINYSIP_ECHO_MAX_DELAY_MS;
  static constexpr size_t kMaxBlock = 256;  // 16 ms at 16 kHz
  static constexpr uint32_t kStepMs = 4;    // the loudness is compared in steps of 4 ms
  static constexpr size_t kSteps = (TINYSIP_ECHO_MAX_DELAY_MS + 1000) / kStepMs;  // 1 s and the delays

  ~SipEchoCanceller() { end(); }

  /// Starts for a call with the sample rate 8000 or 16000; false when the memory is missing
  bool begin(uint32_t sampleRate) {
    end();
    rate_ = sampleRate;
    block_ = sampleRate >= 16000 ? 256 : 128;
    step_ = sampleRate * kStepMs / 1000;
    maxDelay_ = sampleRate * kMaxDelayMs / 1000;
    histSize_ = maxDelay_ + kRefSize + kMaxBlock;
    hist_ = new int16_t[histSize_];
    refSteps_ = new float[kSteps];
    micSteps_ = new float[kSteps];
    fft_ = new audio_tools::AudioRealFFT();
    if (!hist_ || !refSteps_ || !micSteps_ || !fft_) {
      end();
      return false;
    }
    memset(hist_, 0, sizeof(int16_t) * histSize_);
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
    histWrite_ = 0;
    pending_ = 0;
    inFill_ = 0;
    outCount_ = block_;  // one block of silence: process() always has the samples it was given
    memset(out_, 0, sizeof(int16_t) * block_);
    outPos_ = 0;
    delay_ = 0;
    found_ = false;
    memset(refSteps_, 0, sizeof(float) * kSteps);
    memset(micSteps_, 0, sizeof(float) * kSteps);
    stepPos_ = 0;
    stepFill_ = 0;
    stepsSinceCheck_ = 0;
    refSum_ = micSum_ = 0;
    return true;
  }

  /// Frees the canceller
  void end() {
    delete mdf_;
    mdf_ = nullptr;
    delete fft_;
    fft_ = nullptr;
    delete[] hist_;
    hist_ = nullptr;
    delete[] refSteps_;
    refSteps_ = nullptr;
    delete[] micSteps_;
    micSteps_ = nullptr;
  }

  /// True after begin() worked
  bool isActive() const { return mdf_ != nullptr; }

  /// The delay of the echo that was found, in samples (0 before one is found)
  size_t delaySamples() const { return delay_; }
  /// True once a delay was found
  bool hasDelay() const { return found_; }

  /// The audio that went to the speaker
  void played(const int16_t* s, size_t n) {
    if (!mdf_) return;
    for (size_t i = 0; i < n; i++) {
      if (pending_ == kRefSize) pending_--;  // the microphone is behind: the oldest is not waited for
      hist_[histWrite_] = s[i];
      histWrite_ = (histWrite_ + 1) % histSize_;
      pending_++;
    }
  }

  /// Filters the microphone's audio in place (the result is one block later)
  void process(int16_t* s, size_t n) {
    if (!mdf_) return;
    for (size_t i = 0; i < n; i++) {
      in_[inFill_] = s[i];
      // the reference sample at the same time (without the delay): for the loudness
      play_[inFill_] = takeReference();
      inFill_++;
      if (inFill_ == block_) {
        runBlock();
        inFill_ = 0;
      }
      s[i] = pop();
    }
  }

 private:
  static constexpr size_t kRefSize = 4 * kMaxBlock;  // the reference that waits for the microphone
  static constexpr size_t kOutSize = 2 * kMaxBlock;

  audio_tools::AudioRealFFT* fft_ = nullptr;
  audio_tools::MDFEchoCancellation<int16_t>* mdf_ = nullptr;
  uint32_t rate_ = 8000;
  size_t block_ = 128;
  // the reference: the history of what was played; pending_ samples of it are not yet matched to the
  // microphone. The sample matched to the microphone now is at histWrite_ - pending_.
  int16_t* hist_ = nullptr;
  size_t histSize_ = 0;
  size_t histWrite_ = 0;
  size_t pending_ = 0;
  size_t maxDelay_ = 0;
  size_t delay_ = 0;
  bool found_ = false;
  int16_t in_[kMaxBlock];
  int16_t play_[kMaxBlock];  // the reference at the time of each microphone sample (no delay)
  size_t inFill_ = 0;
  int16_t out_[kOutSize];
  size_t outPos_ = 0;
  size_t outCount_ = 0;
  // the loudness in steps of 4 ms, of the reference (without the delay) and of the microphone
  size_t step_ = 32;
  float* refSteps_ = nullptr;
  float* micSteps_ = nullptr;
  size_t stepPos_ = 0;
  size_t stepFill_ = 0;
  size_t stepsSinceCheck_ = 0;
  float refSum_ = 0;
  float micSum_ = 0;

  // The reference sample matched to the microphone now (silence when nothing was played)
  int16_t takeReference() {
    if (pending_ == 0) {  // nothing played: silence goes into the history too
      hist_[histWrite_] = 0;
      histWrite_ = (histWrite_ + 1) % histSize_;
      return 0;
    }
    const int16_t v = hist_[(histWrite_ + histSize_ - pending_) % histSize_];
    pending_--;
    return v;
  }

  // The reference sample that is `ago` samples older than the sample now matched to the microphone
  int16_t referenceAgo(size_t ago) const {
    return hist_[(histWrite_ + 2 * histSize_ - pending_ - 1 - ago) % histSize_];
  }

  void runBlock() {
    // the reference of this block, delay_ samples earlier: its first sample is block_ - 1 + delay_ ago
    int16_t play[kMaxBlock];
    for (size_t i = 0; i < block_; i++) play[i] = referenceAgo(delay_ + block_ - 1 - i);
    int16_t clean[kMaxBlock];
    mdf_->cancel(in_, play, clean);
    for (size_t i = 0; i < block_; i++) out_[(outPos_ + outCount_ + i) % kOutSize] = clean[i];
    outCount_ += block_;
    loudness();
  }

  // The loudness of this block in steps of 4 ms, and once a second the delay
  void loudness() {
    for (size_t i = 0; i < block_; i++) {
      refSum_ += fabsf(static_cast<float>(play_[i]));
      micSum_ += fabsf(static_cast<float>(in_[i]));
      if (++stepFill_ == step_) {
        refSteps_[stepPos_] = refSum_ / step_;
        micSteps_[stepPos_] = micSum_ / step_;
        stepPos_ = (stepPos_ + 1) % kSteps;
        refSum_ = micSum_ = 0;
        stepFill_ = 0;
        if (++stepsSinceCheck_ >= 1000 / kStepMs) {
          stepsSinceCheck_ = 0;
          findDelay();
        }
      }
    }
  }

  // Compares the last second of the microphone's loudness with the reference's at each delay
  void findDelay() {
    const size_t window = 1000 / kStepMs;
    const size_t maxLag = kMaxDelayMs / kStepMs;
    // the microphone's last second, without its mean
    float micMean = 0;
    for (size_t k = 0; k < window; k++) micMean += micSteps_[idx(k)];
    micMean /= window;
    float micVar = 0;
    for (size_t k = 0; k < window; k++) {
      const float m = micSteps_[idx(k)] - micMean;
      micVar += m * m;
    }
    if (micVar <= 0) return;
    float best = 0;
    size_t bestLag = 0;
    for (size_t lag = 0; lag <= maxLag; lag++) {
      float refMean = 0;
      for (size_t k = 0; k < window; k++) refMean += refSteps_[idx(k + lag)];
      refMean /= window;
      float c = 0, refVar = 0;
      for (size_t k = 0; k < window; k++) {
        const float r = refSteps_[idx(k + lag)] - refMean;
        c += (micSteps_[idx(k)] - micMean) * r;
        refVar += r * r;
      }
      if (refVar <= 0) continue;
      const float corr = c / sqrtf(micVar * refVar);
      if (corr > best) {
        best = corr;
        bestLag = lag;
      }
    }
    if (best < 0.5f) return;  // the far end was silent, or the echo is not clear
    // the filter starts a little before the echo: 8 ms
    const size_t lagSamples = bestLag * step_;
    const size_t margin = 2 * step_;
    size_t delay = lagSamples > margin ? lagSamples - margin : 0;
    if (delay > maxDelay_) delay = maxDelay_;
    const size_t tail = rate_ * kTailMs / 1000;
    // a change within the filter's reach is left to the filter; a larger one starts it again
    if (!found_ || delay + tail / 2 < delay_ || delay > delay_ + tail / 2) {
      delay_ = delay;
      found_ = true;
      mdf_->reset();
    }
  }

  // The step k steps before the newest one
  size_t idx(size_t k) const { return (stepPos_ + 2 * kSteps - 1 - k) % kSteps; }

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
