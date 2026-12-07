#pragma once
// Echo cancellation for a call: removes the far end's voice, as it comes back from the speaker into the
// microphone, before the microphone's audio is sent.
//
// What went to the speaker is the reference (played()); the microphone's audio is filtered with it
// (process()). Both are called at the pace of the audio.
//
//   - SipEchoCancellerBase: what SipMedia needs of a canceller. SipMedia::setEchoCanceller() (or
//     Telephone::setEchoCanceller()) takes any of them. There is no default: the sketch defines the
//     canceller and sets it, and only then can echo cancellation be turned on.
//   - SipAlignedEchoCanceller: finds the delay of the echo and gives the filter the reference that
//     much later. A subclass supplies the filter (cancelBlock()).
//   - SipEchoCanceller: the MDF canceller of arduino-audio-tools (MDFEchoCancellation, the speexdsp
//     algorithm), with an FFT of arduino-audio-tools that the sketch gives it (on an ESP32 the fastest
//     is AudioESP32FFT of esp32-fft).
//   - SipLMSEchoCanceller (SipLMSEchoCanceller.h): an LMSEchoCancellationStream of arduino-audio-tools
//     that the sketch defines.
//
// The echo comes late: the audio waits in the speaker's and the microphone's buffers (the I2S DMA
// buffers, I2S_BUFFER_COUNT x I2S_BUFFER_SIZE: 136 ms at 8 kHz on the Hosyond ESP32-S3 board with
// 6 x 128 frames; tests/device/EchoMeasure measures it), then comes the room. A filter covers only a
// short time (TINYSIP_ECHO_TAIL_MS for MDF); longer would cost too much. So the delay is measured while
// the call runs: the loudness of the reference and of the microphone (in steps of 4 ms) are compared at
// delays up to TINYSIP_ECHO_MAX_DELAY_MS, once a second, and the reference is given to the filter that
// much later. When the delay changes, the filter starts learning again.
//
// The audio is collected into blocks for the filter (MDF: 128 samples at 8 kHz, 256 at 16 kHz, the size
// of its FFT), so the microphone's audio is one block later than without it.

#include "TinySIP/SipConfig.h"

#if TINYSIP_HAS_AUDIOTOOLS && TINYSIP_USE_ECHO_CANCELLATION

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "AudioTools/AEC/MDFEchoCancellation.h"
#include "AudioTools/FFT/AudioFFT.h"

namespace tinysip {

/**
 * @brief What SipMedia needs of an echo canceller (SipMedia::setEchoCanceller()).
 *
 * begin() when a call starts, end() when it ends; between them played() with what went to the speaker
 * and process() with the microphone's audio, which it filters in place.
 */
class SipEchoCancellerBase {
 public:
  virtual ~SipEchoCancellerBase() = default;
  /// Starts for a call with the sample rate 8000 or 16000; false when it cannot (memory)
  virtual bool begin(uint32_t sampleRate) = 0;
  /// Frees what the call needed
  virtual void end() = 0;
  /// True after begin() worked
  virtual bool isActive() const = 0;
  /// The audio that went to the speaker
  virtual void played(const int16_t* s, size_t n) = 0;
  /// Filters the microphone's audio in place
  virtual void process(int16_t* s, size_t n) = 0;
};

/**
 * @brief An echo canceller that finds how late the echo comes and gives its filter the reference that
 * much later. A subclass supplies the filter.
 *
 * The subclass implements blockSamples(), startFilter(), stopFilter(), resetFilter(), tailSamples()
 * and cancelBlock(); its destructor calls end().
 */
class SipAlignedEchoCanceller : public SipEchoCancellerBase {
 public:
  static constexpr uint32_t kMaxDelayMs = TINYSIP_ECHO_MAX_DELAY_MS;
  static constexpr size_t kMaxBlock = 256;  // 16 ms at 16 kHz
  static constexpr uint32_t kStepMs = 4;    // the loudness is compared in steps of 4 ms
  static constexpr size_t kSteps = (TINYSIP_ECHO_MAX_DELAY_MS + 1000) / kStepMs;  // 1 s and the delays

  ~SipAlignedEchoCanceller() override { freeBuffers(); }

  bool begin(uint32_t sampleRate) override {
    end();
    rate_ = sampleRate;
    block_ = blockSamples(sampleRate);
    if (block_ == 0 || block_ > kMaxBlock) return false;
    step_ = sampleRate * kStepMs / 1000;
    maxDelay_ = sampleRate * kMaxDelayMs / 1000;
    histSize_ = maxDelay_ + kRefSize + kMaxBlock;
    hist_ = new int16_t[histSize_];
    refSteps_ = new float[kSteps];
    micSteps_ = new float[kSteps];
    if (!hist_ || !refSteps_ || !micSteps_ || !startFilter(sampleRate, block_)) {
      end();
      return false;
    }
    memset(hist_, 0, sizeof(int16_t) * histSize_);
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
    active_ = true;
    return true;
  }

  void end() override {
    if (active_ || hist_) stopFilter();
    active_ = false;
    freeBuffers();
  }

  bool isActive() const override { return active_; }

  /// The delay of the echo that was found, in samples (0 before one is found)
  size_t delaySamples() const { return delay_; }
  /// True once a delay was found
  bool hasDelay() const { return found_; }

  void played(const int16_t* s, size_t n) override {
    if (!active_) return;
    for (size_t i = 0; i < n; i++) {
      if (pending_ == kRefSize) pending_--;  // the microphone is behind: the oldest is not waited for
      hist_[histWrite_] = s[i];
      histWrite_ = (histWrite_ + 1) % histSize_;
      pending_++;
    }
  }

  /// Filters the microphone's audio in place (the result is one block later)
  void process(int16_t* s, size_t n) override {
    if (!active_) return;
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

 protected:
  /// The samples of a block of the filter at the sample rate (at most kMaxBlock)
  virtual size_t blockSamples(uint32_t sampleRate) const = 0;
  /// Creates the filter for a call; false when it cannot
  virtual bool startFilter(uint32_t sampleRate, size_t block) = 0;
  /// Frees the filter (also when startFilter() failed or was not called)
  virtual void stopFilter() = 0;
  /// The delay changed: the filter starts learning again
  virtual void resetFilter() = 0;
  /// The length of the echo the filter covers after the delay, in samples
  virtual size_t tailSamples() const = 0;
  /// Removes the echo of ref from mic (block samples each) into out
  virtual void cancelBlock(const int16_t* mic, const int16_t* ref, int16_t* out, size_t n) = 0;

  uint32_t sampleRate() const { return rate_; }

 private:
  static constexpr size_t kRefSize = 4 * kMaxBlock;  // the reference that waits for the microphone
  static constexpr size_t kOutSize = 2 * kMaxBlock;

  bool active_ = false;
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

  void freeBuffers() {
    delete[] hist_;
    hist_ = nullptr;
    delete[] refSteps_;
    refSteps_ = nullptr;
    delete[] micSteps_;
    micSteps_ = nullptr;
  }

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
    cancelBlock(in_, play, clean, block_);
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
    const size_t tail = tailSamples();
    // a change within the filter's reach is left to the filter; a larger one starts it again
    if (!found_ || delay + tail / 2 < delay_ || delay > delay_ + tail / 2) {
      delay_ = delay;
      found_ = true;
      resetFilter();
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

/**
 * @brief Removes the echo of the speaker from the microphone's audio with the MDF canceller of
 * arduino-audio-tools (MDFEchoCancellation), after finding how late it comes.
 *
 * It covers TINYSIP_ECHO_TAIL_MS after the delay; blocks of 128 samples (8 kHz) or 256 (16 kHz). The
 * sketch gives it the FFT:
 *
 *   #include "AudioTools/FFT/AudioESP32FFT.h"  // esp32-fft: the fastest on an ESP32
 *   audio_tools::AudioESP32FFT fft;          // or AudioRealFFT, AudioEspressifFFT
 *   tinysip::SipEchoCanceller aec(fft);
 *   ...
 *   telephone.setEchoCanceller(aec);
 *   telephone.setEchoCancellation(true);
 *
 * The FFT must be correct for MDF: on an ESP32-S3 AudioESP32FFT, AudioRealFFT and AudioEspressifFFT
 * are (docs/echo-cancellation.md).
 */
class SipEchoCanceller : public SipAlignedEchoCanceller {
 public:
  static constexpr uint32_t kTailMs = TINYSIP_ECHO_TAIL_MS;  // the echo the filter covers

  /// With the sketch's FFT (it must live as long as this)
  explicit SipEchoCanceller(audio_tools::AudioFFTBase& fft) : p_fft_(&fft) {}
  ~SipEchoCanceller() override { end(); }

  /// The FFT from the next call on
  void setFFT(audio_tools::AudioFFTBase& fft) { p_fft_ = &fft; }
  /// The FFT it uses
  audio_tools::AudioFFTBase& fft() const { return *p_fft_; }

 protected:
  size_t blockSamples(uint32_t sampleRate) const override { return sampleRate >= 16000 ? 256 : 128; }

  bool startFilter(uint32_t sampleRate, size_t block) override {
    audio_tools::AudioFFTBase* fft = p_fft_;
    auto cfg = fft->defaultConfig(audio_tools::RXTX_MODE);
    cfg.length = static_cast<int>(block);  // MDF's frame; it begins the FFT again with 2 x block
    cfg.channels = 1;
    cfg.bits_per_sample = 16;
    cfg.sample_rate = static_cast<int>(sampleRate);
    if (!fft->begin(cfg)) return false;
    fft_ = fft;
    const int tail = static_cast<int>(sampleRate * kTailMs / 1000);
    mdf_ = new audio_tools::MDFEchoCancellation<int16_t>(tail, *fft);
    if (!mdf_) return false;
    mdf_->reset();  // creates its state: setSamplingRate() needs it
    if (!mdf_->getState()) return false;
    mdf_->setSamplingRate(static_cast<int>(sampleRate));
    return true;
  }

  void stopFilter() override {
    delete mdf_;  // ends the FFT's driver
    mdf_ = nullptr;
    if (fft_ != nullptr) fft_->end();
    fft_ = nullptr;
  }

  void resetFilter() override { mdf_->reset(); }

  size_t tailSamples() const override { return sampleRate() * kTailMs / 1000; }

  void cancelBlock(const int16_t* mic, const int16_t* ref, int16_t* out, size_t) override {
    mdf_->cancel(mic, ref, out);
  }

 private:
  audio_tools::AudioFFTBase* p_fft_;          // the sketch's
  audio_tools::AudioFFTBase* fft_ = nullptr;  // the one of this call
  audio_tools::MDFEchoCancellation<int16_t>* mdf_ = nullptr;
};

}  // namespace tinysip

#endif
