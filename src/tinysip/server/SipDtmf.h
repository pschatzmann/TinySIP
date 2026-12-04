#pragma once
// DTMF (touch tones) in the audio of a call. The tones are found with the Goertzel
// filters of arduino-audio-tools (AudioTools/CoreAudio/Analysis/GoerzelStream.h): one
// filter per DTMF frequency, 8 filters, on 16 bit PCM at 8 kHz. Only compiled with
// arduino-audio-tools (see SipRtp.h).

#include <stddef.h>
#include <stdint.h>
#include "tinysip/SipRtp.h"

#ifdef TINYSIP_HAS_AUDIOTOOLS
#include "AudioTools/CoreAudio/Analysis/GoerzelStream.h"

namespace tinysip {

/**
 * @brief Detects DTMF keys in the caller's audio.
 *
 * Detects the DTMF keys (touch tones) in the caller's audio.  Goertzel filters
 * measure the eight DTMF frequencies, and push() reports a key once it has been
 * heard in a block of samples.
 */
class SipDtmf {
 public:
  static constexpr int BLOCK = 205;        // samples per decision: 25.6 ms @ 8 kHz
  static constexpr float MIN_MAGNITUDE = 1.0f;  // a tone of about -40 dBFS at this block size

  /// Creates the detector with its tone filters.
  SipDtmf() {
    static const float freqs[8] = {697, 770, 852, 941, 1209, 1336, 1477, 1633};
    for (int i = 0; i < 8; i++) {
      GoertzelConfig cfg(AudioInfo(8000, 1, 16));
      cfg.target_frequency = freqs[i];
      cfg.block_size = BLOCK;
      cfg.threshold = 0.0f;
      filters_[i].begin(cfg);
    }
  }

  /// Feeds one sample. Returns true and sets digit when a key press is confirmed: the same
  /// key in two blocks in a row, and a silent block (or another key) since the last one.
  bool push(int16_t sample, char& digit) {
    const float x = sample / 32768.0f;
    bool blockDone = false;
    for (auto& f : filters_) blockDone = f.processSample(x) || blockDone;
    if (!blockDone) return false;

    char found = keyOfBlock();
    bool confirmed = false;
    if (found != 0 && found == candidate_) {
      if (!latched_) {
        latched_ = true;
        digit = found;
        confirmed = true;
      }
    } else {
      latched_ = false;
    }
    candidate_ = found;
    return confirmed;
  }

  /// The key with the strongest row and column in the last block, or 0
  char keyOfBlock() const {
    static const char keys[4][4] = {{'1', '2', '3', 'A'}, {'4', '5', '6', 'B'}, {'7', '8', '9', 'C'}, {'*', '0', '#', 'D'}};
    int row = -1, col = -1;
    float rowMag = MIN_MAGNITUDE, colMag = MIN_MAGNITUDE;
    for (int r = 0; r < 4; r++) {
      float m = filters_[r].getMagnitude();
      if (m > rowMag) {
        rowMag = m;
        row = r;
      }
    }
    for (int c = 0; c < 4; c++) {
      float m = filters_[4 + c].getMagnitude();
      if (m > colMag) {
        colMag = m;
        col = c;
      }
    }
    if (row < 0 || col < 0) return 0;
    return keys[row][col];
  }

  /// Forgets the detection state, including the tone in progress.
  void reset() {
    candidate_ = 0;
    latched_ = false;
  }

 private:
  GoertzelDetector filters_[8];
  char candidate_ = 0;
  bool latched_ = false;
};

}  // namespace tinysip

#endif  // TINYSIP_HAS_AUDIOTOOLS
