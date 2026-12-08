// Measures the echo of a board, to choose the settings of the echo canceller (see
// docs/echo-cancellation.md, "Measuring the echo of a board"). Nothing is sent over the network.
//
// For 8 kHz (G.711) and 16 kHz (G.722):
//   1. Clicks: plays a 4 ms tone every 500 ms on the speaker and records the microphone, paced like a
//      call (the speaker by the clock after a 40 ms prefill, the microphone one frame behind). The delay
//      of the echo is where the microphone is loudest after each click.
//   2. Noise: plays noise for 8 s and runs SipEchoCanceller (MDF) on the recording, in 20 ms frames as
//      in a call: the delay it found, the echo it removed and the CPU time it took. Then the same with
//      SipLMSEchoCanceller (the LMS filter of arduino-audio-tools) for the settings in kLms.
// Then it prints the settings it suggests. All lines of the result start with RESULT.
//
// Put the board where it is used (in its case, on the table) and keep the room quiet. The speaker is loud.
// Needs PSRAM (two recordings of 8 s at 16 kHz: 512 KB).
//
// The board: the audio of the board of the header (its speaker and microphone: one codec). The I2S buffers are I2S_BUFFER_COUNT x
// I2S_BUFFER_SIZE frames (SipConfig.h): define them before the includes to measure other sizes, e.g.
//   #define I2S_BUFFER_SIZE 256

#include <algorithm>

#include <TinySIP.h>
#include <AudioTools/FFT/AudioESP32FFT.h>  // esp32-fft: the FFT of the echo canceller
#include <TinySIP/SipLMSEchoCanceller.h>
#include <TinySIP/boards/HosyondESP32S3_28.h>

// the FFT of the MDF canceller, as in the TelephoneGUI example: esp32-fft, the fastest on an ESP32
audio_tools::AudioESP32FFT echoFFT;
using namespace tinysip;
// the codec of the board: the speaker and the microphone are one stream
audio_tools::AudioStream& audio = board.speaker();

static const uint32_t kClickSeconds = 4;  // 1 s of silence (the room), then the clicks
static const uint32_t kNoiseSeconds = 8;  // 1 s of silence, then the noise

// The LMS filters that are tried after the MDF canceller: the echo they cover after the delay, and
// their step size
struct LmsSetting {
  uint32_t tailMs;
  float mu;
};
static const LmsSetting kLms[] = {{16, 1e-10f}, {16, 3e-10f}, {32, 1e-10f}};

/// The result of one sample rate
struct Echo {
  uint32_t rate = 0;
  float delayMs = -1;    // the delay of the echo (the median over the clicks); -1: none heard
  float roomRms = 0;     // the microphone without anything played
  float echoRms = 0;     // the microphone while the noise played
  float removedDb = 0;   // what the canceller removed
  float foundMs = -1;    // the delay the canceller found; -1: none
  float cpuPercent = 0;  // the canceller's time per time of audio
};

static int16_t* alloc(size_t samples) {
#if defined(ESP32)
  return static_cast<int16_t*>(ps_malloc(samples * sizeof(int16_t)));
#else
  return static_cast<int16_t*>(malloc(samples * sizeof(int16_t)));
#endif
}

static float rms(const int16_t* x, size_t from, size_t to) {
  double e = 0;
  for (size_t i = from; i < to; i++) e += static_cast<double>(x[i]) * x[i];
  return to > from ? static_cast<float>(sqrt(e / (to - from))) : 0;
}

/// Plays ref and records mic (both `total` samples), paced like a call
static void playAndRecord(uint32_t rate, const int16_t* ref, int16_t* mic, size_t total) {
  const size_t frame = rate / 50;  // 20 ms
  size_t played = 0, recorded = 0;
  int16_t buf[320];
  const uint32_t start = millis();
  while (recorded < total) {
    const uint32_t ms = millis() - start;
    // the speaker: the frames due by the clock, after a prefill of 40 ms (the jitter buffer's)
    const uint64_t dueOut = ms >= 40 ? static_cast<uint64_t>(ms - 40) * rate / 1000 : 0;
    while (played + frame <= dueOut && played + frame <= total) {
      audio.write(reinterpret_cast<const uint8_t*>(&ref[played]), frame * 2);
      played += frame;
    }
    // the microphone: only what has been in its buffer for one frame (as SipMedia reads it)
    uint64_t dueIn = static_cast<uint64_t>(ms) * rate / 1000;
    dueIn = dueIn > frame ? dueIn - frame : 0;
    while (recorded < dueIn && recorded < total) {
      size_t n = dueIn - recorded;
      if (n > frame) n = frame;
      if (n > total - recorded) n = total - recorded;
      const size_t got = audio.readBytes(reinterpret_cast<uint8_t*>(buf), n * 2) / 2;
      memcpy(&mic[recorded], buf, got * 2);
      recorded += got;
      if (got < n) break;
    }
    delay(1);
  }
}

/// 1. The delay of the echo, from clicks
static bool measureClicks(Echo& r) {
  const uint32_t rate = r.rate;
  const size_t total = rate * kClickSeconds;
  int16_t* ref = alloc(total);
  int16_t* mic = alloc(total);
  if (!ref || !mic) {
    Serial.println("RESULT not enough memory (PSRAM)");
    free(ref);
    free(mic);
    return false;
  }
  const size_t period = rate / 2;  // a click every 500 ms
  for (size_t n = 0; n < total; n++) {
    const size_t inPeriod = n % period;
    const bool click = n >= rate && inPeriod < rate / 250;  // 4 ms of 1 kHz
    ref[n] = click ? static_cast<int16_t>(12000 * sin(2 * M_PI * 1000.0 * inPeriod / rate)) : 0;
  }
  playAndRecord(rate, ref, mic, total);
  r.roomRms = rms(mic, rate / 5, rate);

  // each click: where in the 500 ms after it the microphone is loudest (windows of 2 ms)
  const size_t win = rate / 500;
  float delays[16];
  size_t count = 0;
  String text;
  for (size_t b = rate; b + period <= total && count < 16; b += period) {
    double bestE = 0;
    size_t bestAt = 0;
    for (size_t i = b; i + win <= b + period; i += win / 2) {
      double e = 0;
      for (size_t k = i; k < i + win; k++) e += static_cast<double>(mic[k]) * mic[k];
      if (e > bestE) {
        bestE = e;
        bestAt = i;
      }
    }
    const float level = sqrt(bestE / win);
    const float ms = (bestAt - b) * 1000.0f / rate;
    text += String(ms, 0) + " ms (" + String(static_cast<int>(level)) + ")  ";
    if (level > 4 * r.roomRms + 50) delays[count++] = ms;  // heard above the room
  }
  Serial.printf("RESULT %u Hz clicks: the room %.0f rms; the loudest after each click: %s\n", rate, r.roomRms,
                text.c_str());
  if (count >= 3) {
    std::sort(delays, delays + count);
    r.delayMs = delays[count / 2];
  }
  free(ref);
  free(mic);
  return true;
}

/// 2. The echo canceller on noise
static bool measureCanceller(Echo& r) {
  const uint32_t rate = r.rate;
  const size_t frame = rate / 50;
  const size_t total = rate * kNoiseSeconds;
  int16_t* ref = alloc(total);
  int16_t* mic = alloc(total);
  if (!ref || !mic) {
    Serial.println("RESULT not enough memory (PSRAM)");
    free(ref);
    free(mic);
    return false;
  }
  uint32_t seed = 12345;
  for (size_t n = 0; n < total; n++) {
    seed = seed * 1103515245u + 12345u;
    ref[n] = n >= rate ? static_cast<int16_t>((static_cast<int>((seed >> 16) & 0x7fff) - 16384) / 3) : 0;
  }
  playAndRecord(rate, ref, mic, total);
  r.echoRms = rms(mic, total - 2 * rate, total);
  // the recording, for the LMS filter after it
  int16_t* recorded = alloc(total);
  if (recorded) memcpy(recorded, mic, total * sizeof(int16_t));

  auto* aec = new SipEchoCanceller(echoFFT);  // large: not on the stack
  if (!aec->begin(rate)) {
    Serial.println("RESULT the echo canceller did not start (memory)");
    delete aec;
    free(ref);
    free(mic);
    return false;
  }
  uint32_t us = 0;
  for (size_t f = 0; f + frame <= total; f += frame) {
    const uint32_t t = micros();
    aec->played(&ref[f], frame);
    aec->process(&mic[f], frame);  // in place: mic is now what would be sent
    us += micros() - t;
  }
  const float left = rms(mic, total - 2 * rate, total);  // the last 2 s: the filter has learned
  r.removedDb = 20 * log10f(r.echoRms / (left + 1));
  r.foundMs = aec->hasDelay() ? aec->delaySamples() * 1000.0f / rate : -1;
  r.cpuPercent = us / (total * 1000.0f / rate) / 10.0f;
  Serial.printf(
      "RESULT %u Hz canceller: the echo %.0f rms, %.0f rms left: %.1f dB removed (%.1f dB above the room); "
      "delay found: %s%.0f ms; CPU %.0f %% of a core\n",
      rate, r.echoRms, left, r.removedDb, 20 * log10f((left + 1) / (r.roomRms + 1)), r.foundMs >= 0 ? "" : "none ",
      r.foundMs >= 0 ? r.foundMs : 0, r.cpuPercent);
  delete aec;

  // the LMS filter of arduino-audio-tools (SipLMSEchoCanceller), on the same recording
  for (size_t k = 0; recorded && k < sizeof(kLms) / sizeof(kLms[0]); k++) {
    memcpy(mic, recorded, total * sizeof(int16_t));
    audio_tools::LMSEchoCancellationStream<int16_t> lms(Serial);  // the stream is not read
    lms.setMu(kLms[k].mu);
    SipLMSEchoCanceller<> canceller(lms, kLms[k].tailMs);
    if (!canceller.begin(rate)) break;
    uint32_t lmsUs = 0;
    for (size_t f = 0; f + frame <= total; f += frame) {
      const uint32_t t = micros();
      canceller.played(&ref[f], frame);
      canceller.process(&mic[f], frame);
      lmsUs += micros() - t;
    }
    const float lmsLeft = rms(mic, total - 2 * rate, total);
    Serial.printf("RESULT %u Hz LMS %u ms, mu %g: %.0f rms left: %.1f dB removed; delay found: %s%.0f ms; CPU %.0f %% of a core\n",
                  rate, kLms[k].tailMs, kLms[k].mu, lmsLeft, 20 * log10f(r.echoRms / (lmsLeft + 1)),
                  canceller.hasDelay() ? "" : "none ", canceller.delaySamples() * 1000.0f / rate,
                  lmsUs / (total * 1000.0f / rate) / 10.0f);
    canceller.end();
  }
  free(recorded);
  free(ref);
  free(mic);
  return true;
}

static void suggest(const Echo* results, size_t n) {
  float maxDelay = -1;
  for (size_t i = 0; i < n; i++)
    if (results[i].delayMs > maxDelay) maxDelay = results[i].delayMs;
  Serial.printf("RESULT the settings: I2S_BUFFER_COUNT %d, I2S_BUFFER_SIZE %d, TINYSIP_ECHO_TAIL_MS %d, "
                "TINYSIP_ECHO_MAX_DELAY_MS %d\n",
                I2S_BUFFER_COUNT, I2S_BUFFER_SIZE, TINYSIP_ECHO_TAIL_MS, TINYSIP_ECHO_MAX_DELAY_MS);
  if (maxDelay < 0) {
    Serial.println("RESULT no echo heard: louder speaker, or no echo cancellation needed");
    return;
  }
  // the delay must be within reach, with room for a slower loop() in a call
  const int need = static_cast<int>(maxDelay * 1.5f + 50 + 49) / 50 * 50;
  if (maxDelay + 50 > TINYSIP_ECHO_MAX_DELAY_MS)
    Serial.printf("RESULT suggestion: the echo comes after up to %.0f ms: #define TINYSIP_ECHO_MAX_DELAY_MS %d\n",
                  maxDelay, need);
  else
    Serial.printf("RESULT suggestion: the echo comes after up to %.0f ms: TINYSIP_ECHO_MAX_DELAY_MS %d is enough "
                  "(%d would do; less is less CPU time once a second)\n",
                  maxDelay, TINYSIP_ECHO_MAX_DELAY_MS, need);
  for (size_t i = 0; i < n; i++) {
    const Echo& r = results[i];
    if (r.delayMs >= 0 && r.foundMs >= 0 && (r.foundMs > r.delayMs || r.foundMs + TINYSIP_ECHO_TAIL_MS < r.delayMs))
      Serial.printf("RESULT warning: at %u Hz the canceller found %.0f ms, the clicks %.0f ms\n", r.rate, r.foundMs,
                    r.delayMs);
    if (r.cpuPercent > 50)
      Serial.printf("RESULT suggestion: at %u Hz the canceller takes %.0f %% of a core: with the GUI on the same "
                    "core try #define TINYSIP_ECHO_TAIL_MS 64\n",
                    r.rate, r.cpuPercent);
    if (r.removedDb < 10)
      Serial.printf("RESULT warning: at %u Hz only %.1f dB were removed: speaker too loud (distortion) or the "
                    "echo is not within the filter\n",
                    r.rate, r.removedDb);
  }
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  board.begin();  // the display and the codec with the settings of the board (RX/TX, buffers)
  audio.setAudioInfo(audio_tools::AudioInfo(8000, 1, 16));
  if (!audio.begin()) {
    Serial.println("RESULT the audio did not start");
    return;
  }
  Echo results[2];
  const uint32_t rates[2] = {8000, 16000};
  for (size_t i = 0; i < 2; i++) {
    results[i].rate = rates[i];
    audio.setAudioInfo(audio_tools::AudioInfo(rates[i], 1, 16));
    delay(500);
    if (!measureClicks(results[i])) return;
    delay(500);
    if (!measureCanceller(results[i])) return;
  }
  suggest(results, 2);
  Serial.println("RESULT done");
}

void loop() {}
