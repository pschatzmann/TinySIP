#pragma once
// Echo cancellation with the LMS filter of arduino-audio-tools (LMSEchoCancellationStream), defined in
// the sketch and given to the phone:
//
//   audio_tools::LMSEchoCancellationStream<int16_t> lms(mic);  // the stream is not read
//   tinysip::SipLMSEchoCanceller aec(lms, 16);                 // covers 16 ms after the delay
//   ...
//   lms.setMu(1e-10f);                                         // see below
//   telephone.setEchoCanceller(aec);                           // or client.media().setEchoCanceller(aec)
//   telephone.setEchoCancellation(true);
//
// SipAlignedEchoCanceller finds the delay of the echo, so the LMS filter needs to cover only the room
// after it: tailMs. For each call the adapter sets the filter's length to tailMs at the call's sample
// rate and its lag to 0, and starts it again (reset()). Its step size (setMu()) stays with the sketch.
//
// LMSEchoCancellationStream is plain LMS on the 16 bit samples: its step size must be tiny, and depends
// on the loudness of the speaker's audio and on the filter's length (it diverges when too large: with
// loud audio and 128 taps 1e-10 is safe, 1e-9 is not). It has no protection against double talk. It
// takes about 2 x the filter's length multiplications a sample (16 ms on an ESP32-S3: 14 % of a core at
// 8 kHz, 52 % at 16 kHz), and works on blocks of 32 samples.

#include "TinySIP/SipEchoCanceller.h"

#if TINYSIP_HAS_AUDIOTOOLS && TINYSIP_USE_ECHO_CANCELLATION

#include "AudioTools/AEC/LMSEchoCancellationStream.h"

namespace tinysip {

/**
 * @brief Echo cancellation with an LMSEchoCancellationStream of arduino-audio-tools that the sketch
 * defines: the delay of the echo is found here, the LMS filter covers tailMs after it.
 */
template <typename LMS = audio_tools::LMSEchoCancellationStream<int16_t>>
class SipLMSEchoCanceller : public SipAlignedEchoCanceller {
 public:
  /// lms: the sketch's filter (its step size is set there); tailMs: the echo it covers after the delay
  explicit SipLMSEchoCanceller(LMS& lms, uint32_t tailMs = 16) : lms_(lms), tailMs_(tailMs) {}
  ~SipLMSEchoCanceller() override { end(); }

  /// The echo the filter covers after the delay, in ms (from the next call on)
  void setTailMs(uint32_t ms) { tailMs_ = ms; }
  uint32_t tailMs() const { return tailMs_; }

 protected:
  size_t blockSamples(uint32_t) const override { return 32; }

  bool startFilter(uint32_t sampleRate, size_t) override {
    const size_t taps = sampleRate * tailMs_ / 1000;
    lms_.setLag(0);  // the reference comes delayed already
    lms_.setFilterLen(taps > 0 ? taps : 1);
    lms_.reset();
    return true;
  }

  void stopFilter() override {}

  void resetFilter() override { lms_.reset(); }

  size_t tailSamples() const override { return sampleRate() * tailMs_ / 1000; }

  void cancelBlock(const int16_t* mic, const int16_t* ref, int16_t* out, size_t n) override {
    lms_.cancel(mic, ref, out, n);
  }

 private:
  LMS& lms_;
  uint32_t tailMs_;
};

}  // namespace tinysip

#endif
