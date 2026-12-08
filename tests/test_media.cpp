// G.711 audio over RTP between two SipMedia endpoints on the loopback interface.
// Only built when arduino-audio-tools is available (SipRtp.h defines TINYSIP_HAS_AUDIOTOOLS).

#include "TestHarness.h"
#include "TinySIP.h"
#include "TinySIP/server/SipRecording.h"
#include "TinySIP/SipLMSEchoCanceller.h"
#include "AudioTools/FFT/AudioRealFFT.h"
// the FFT of the MDF canceller, as the sketches have it: esp32-fft
#include "AudioTools/FFT/AudioESP32FFT.h"
using TestFFT = audio_tools::AudioESP32FFT;

#if defined(TINYSIP_HAS_AUDIOTOOLS)

#include <WiFiUdp.h>

#include <math.h>
#include <vector>

using namespace tinysip;

namespace {

/// A byte buffer that can be read like a stream (the microphone)
class TestMemoryInput : public Stream {
 public:
  explicit TestMemoryInput(const std::vector<uint8_t>& data) : data(data) {}
  int available() override { return (int)(data.size() - pos); }
  int read() override { return pos < data.size() ? data[pos++] : -1; }
  int peek() override { return pos < data.size() ? data[pos] : -1; }
  size_t write(uint8_t) override { return 0; }

 private:
  std::vector<uint8_t> data;
  size_t pos = 0;
};

/// Collects the written bytes (the speaker)
class TestMemoryOutput : public Print {
 public:
  size_t write(uint8_t b) override {
    bytes.push_back(b);
    return 1;
  }
  size_t write(const uint8_t* buf, size_t n) override {
    bytes.insert(bytes.end(), buf, buf + n);
    return n;
  }
  std::vector<uint8_t> bytes;
};

}  // namespace

TEST_CASE(media_g711_pcma_roundtrip_over_loopback) {
  WiFiUDP udpA, udpB;
  SipMedia a, b;
  IPAddress lo(127, 0, 0, 1);
  CHECK(a.begin(udpA, 16000, lo, 16002, SipSdp::PT_PCMA));
  CHECK(b.begin(udpB, 16002, lo, 16000, SipSdp::PT_PCMA));

  // 200 ms of a 440 Hz tone at 8 kHz, 16 bit mono
  const int samples = 1600;
  std::vector<int16_t> original(samples);
  std::vector<uint8_t> pcm(samples * 2);
  for (int i = 0; i < samples; i++) {
    original[i] = (int16_t)(8000.0 * sin(2.0 * M_PI * 440.0 * i / 8000.0));
    pcm[2 * i] = (uint8_t)(original[i] & 0xFF);
    pcm[2 * i + 1] = (uint8_t)((original[i] >> 8) & 0xFF);
  }
  TestMemoryInput mic(pcm);
  TestMemoryOutput speaker;
  a.setInput(mic);
  b.setOutput(speaker);

  uint32_t start = millis();
  while (speaker.bytes.size() < pcm.size() && millis() - start < 3000) {
    a.loop();
    b.loop();
    delay(1);
  }
  CHECK(a.packetsSent() == samples / SipMedia::FRAME_SAMPLES);
  CHECK(b.packetsReceived() == samples / SipMedia::FRAME_SAMPLES);
  CHECK(speaker.bytes.size() == pcm.size());

  // A-law quantization: the decoded tone stays close to the original
  int maxError = 0;
  size_t n = speaker.bytes.size() / 2;
  for (size_t i = 0; i < n && i < (size_t)samples; i++) {
    int16_t v = (int16_t)(speaker.bytes[2 * i] | (speaker.bytes[2 * i + 1] << 8));
    int err = abs(v - original[i]);
    if (err > maxError) maxError = err;
  }
  CHECK(maxError < 600);
  a.end();
  b.end();
}

#if TINYSIP_USE_G722

// G.722: 16 kHz audio, 320 samples a packet of 160 bytes; the RTP timestamp counts 160 a packet
TEST_CASE(media_g722_roundtrip_over_loopback) {
  WiFiUDP udpA, udpB;
  SipMedia a, b;
  IPAddress lo(127, 0, 0, 1);
  CHECK(a.begin(udpA, 16010, lo, 16012, SipSdp::PT_G722));
  CHECK(b.begin(udpB, 16012, lo, 16010, SipSdp::PT_G722));
  CHECK(a.sampleRate() == 16000);
  CHECK(a.frameSamples() == SipMedia::MAX_FRAME_SAMPLES);

  // 200 ms of a 1 kHz tone at 16 kHz
  const int samples = 3200;
  std::vector<int16_t> original(samples);
  std::vector<uint8_t> pcm(samples * 2);
  for (int i = 0; i < samples; i++) {
    original[i] = (int16_t)(8000.0 * sin(2.0 * M_PI * 1000.0 * i / 16000.0));
    pcm[2 * i] = (uint8_t)(original[i] & 0xFF);
    pcm[2 * i + 1] = (uint8_t)((original[i] >> 8) & 0xFF);
  }
  TestMemoryInput mic(pcm);
  TestMemoryOutput speaker;
  a.setInput(mic);
  b.setOutput(speaker);
  uint32_t start = millis();
  while (speaker.bytes.size() < pcm.size() && millis() - start < 3000) {
    a.loop();
    b.loop();
    delay(1);
  }
  CHECK(a.packetsSent() == samples / SipMedia::MAX_FRAME_SAMPLES);
  CHECK(b.packetsReceived() == samples / SipMedia::MAX_FRAME_SAMPLES);
  CHECK(speaker.bytes.size() == pcm.size());

  // the codec has a delay of a few samples: the tone comes back with about the same energy
  double inEnergy = 0, outEnergy = 0;
  const size_t n = speaker.bytes.size() / 2;
  for (size_t i = 320; i < n; i++) {  // after the first packet
    int16_t v = (int16_t)(speaker.bytes[2 * i] | (speaker.bytes[2 * i + 1] << 8));
    outEnergy += (double)v * v;
    inEnergy += (double)original[i] * original[i];
  }
  CHECK(outEnergy > 0.7 * inEnergy && outEnergy < 1.3 * inEnergy);
  a.end();
  b.end();
}

TEST_CASE(media_g722_packet_has_160_bytes_and_8khz_timestamps) {
  WiFiUDP udpA, raw;
  SipMedia a;
  IPAddress lo(127, 0, 0, 1);
  CHECK(raw.begin(16022));
  CHECK(a.begin(udpA, 16020, lo, 16022, SipSdp::PT_G722));
  std::vector<int16_t> frame(SipMedia::MAX_FRAME_SAMPLES, 1000);
  CHECK(a.sendSamples(frame.data(), frame.size()));
  CHECK(a.sendSamples(frame.data(), frame.size()));
  uint32_t stamps[2] = {0, 0};
  int got = 0;
  uint32_t start = millis();
  while (got < 2 && millis() - start < 1000) {
    int size = raw.parsePacket();
    if (size <= 0) {
      delay(1);
      continue;
    }
    uint8_t buf[600];
    int n = raw.read(buf, sizeof(buf));
    SipRtpHeader h;
    const uint8_t* data = nullptr;
    size_t len = 0;
    CHECK(SipRtp::parse(buf, (size_t)n, h, data, len));
    CHECK(h.payloadType == SipSdp::PT_G722);
    CHECK(len == 160);
    stamps[got++] = h.timestamp;
  }
  CHECK(got == 2);
  CHECK(stamps[1] - stamps[0] == 160);
  a.end();
  raw.stop();
}

#endif  // TINYSIP_USE_G722

#if TINYSIP_HAS_HELIX

namespace {

/// A RIFF/WAVE file with a 440 Hz tone (16 bit PCM)
std::vector<uint8_t> makeWav(uint32_t rate, uint16_t channels, uint32_t frames) {
  std::vector<uint8_t> w;
  auto tag = [&](const char* t) { for (const char* p = t; *p; p++) w.push_back((uint8_t)*p); };
  auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) w.push_back((uint8_t)(v >> (8 * i))); };
  auto u16 = [&](uint16_t v) { for (int i = 0; i < 2; i++) w.push_back((uint8_t)(v >> (8 * i))); };
  const uint32_t dataBytes = frames * channels * 2;
  tag("RIFF"); u32(36 + dataBytes); tag("WAVE");
  tag("fmt "); u32(16); u16(1); u16(channels); u32(rate); u32(rate * channels * 2);
  u16(channels * 2); u16(16);
  tag("data"); u32(dataBytes);
  for (uint32_t f = 0; f < frames; f++) {
    const int16_t v = (int16_t)(sin(2.0 * 3.14159265358979 * 440.0 * f / rate) * 10000.0);
    for (uint16_t c = 0; c < channels; c++) u16((uint16_t)v);
  }
  return w;
}

int peakOf(const std::vector<int16_t>& pcm) {
  int peak = 0;
  for (int16_t v : pcm) {
    int a = v < 0 ? -(int)v : (int)v;
    if (a > peak) peak = a;
  }
  return peak;
}

}  // namespace

TEST_CASE(recording_wav_44k_stereo_becomes_8k_mono) {
  auto wav = makeWav(44100, 2, 22050);  // 0.5 s
  std::vector<int16_t> pcm;
  String error;
  CHECK(SipRecording::decode(wav.data(), wav.size(), pcm, error));
  CHECK(pcm.size() > 3800 && pcm.size() < 4200);  // 0.5 s at 8 kHz
  CHECK(peakOf(pcm) > 8000 && peakOf(pcm) < 12000);  // the tone survives the conversion
}

TEST_CASE(recording_wav_8k_mono_keeps_its_length) {
  auto wav = makeWav(8000, 1, 4000);  // 0.5 s
  std::vector<int16_t> pcm;
  String error;
  CHECK(SipRecording::decode(wav.data(), wav.size(), pcm, error));
  CHECK(pcm.size() > 3900 && pcm.size() < 4100);
}

TEST_CASE(recording_longer_than_30_seconds_is_cut) {
  auto wav = makeWav(8000, 1, 8000 * 40);  // 40 s
  std::vector<int16_t> pcm;
  String error;
  CHECK(SipRecording::decode(wav.data(), wav.size(), pcm, error));
  CHECK(pcm.size() == SipRecording::MAX_SAMPLES);
}

TEST_CASE(recording_file_over_8_mb_is_refused_before_decoding) {
  // only the length is checked: the bytes are never read
  static const uint8_t byte = 0;
  std::vector<int16_t> pcm;
  String error;
  CHECK(!SipRecording::decode(&byte, SipRecording::MAX_FILE_BYTES + 1, pcm, error));
  CHECK(error.length() > 0);
}

TEST_CASE(recording_rejects_data_that_is_not_audio) {
  std::vector<uint8_t> junk(100, 7);
  std::vector<int16_t> pcm;
  String error;
  CHECK(!SipRecording::decode(junk.data(), junk.size(), pcm, error));
  CHECK(error.length() > 0);
  CHECK(pcm.empty());
}

#endif  // TINYSIP_HAS_HELIX

#if TINYSIP_USE_ECHO_CANCELLATION

namespace {
// Speech-like far-end audio (noise with a changing loudness) and the echo of it in the microphone:
// delayed by delayMs, with three paths, plus a little noise of the room
void makeEcho(uint32_t rate, int delayMs, int seconds, std::vector<int16_t>& far, std::vector<int16_t>& mic) {
  const size_t n = rate * seconds;
  far.assign(n, 0);
  mic.assign(n, 0);
  uint32_t seed = 12345;
  auto noise = [&]() {
    seed = seed * 1103515245u + 12345u;
    return ((int)((seed >> 16) & 0x7fff) - 16384) / 16384.0;
  };
  double lp = 0;
  for (size_t i = 0; i < n; i++) {
    const double env = 0.15 + 0.85 * fabs(sin(i * 2 * M_PI * 2.3 / rate));
    lp = 0.7 * lp + 0.3 * noise();
    far[i] = (int16_t)(lp * 15000 * env);
  }
  const size_t d = rate * delayMs / 1000;
  for (size_t i = 0; i < n; i++) {
    double e = 0;
    if (i >= d) e += 0.5 * far[i - d];
    if (i >= d + 7) e -= 0.25 * far[i - d - 7];
    if (i >= d + 20) e += 0.1 * far[i - d - 20];
    mic[i] = (int16_t)(e + 20 * noise());
  }
}

// The echo that aec leaves in the last two seconds, in dB below the echo in the microphone
double echoReduction(SipEchoCancellerBase& aec, uint32_t rate, int delayMs, int seconds = 6) {
  std::vector<int16_t> far, mic;
  makeEcho(rate, delayMs, seconds, far, mic);
  if (!aec.begin(rate)) return 0;
  std::vector<int16_t> out = mic;
  const size_t frame = rate / 50;  // 20 ms, as in a call
  for (size_t f = 0; f + frame <= far.size(); f += frame) {
    aec.played(&far[f], frame);
    aec.process(&out[f], frame);
  }
  double in = 0, left = 0;
  for (size_t i = far.size() - 2 * rate; i < far.size(); i++) in += (double)mic[i] * mic[i];
  for (size_t i = far.size() - 2 * rate; i < far.size(); i++) left += (double)out[i] * out[i];
  aec.end();
  return 10 * log10((in + 1) / (left + 1));
}

double echoReduction(uint32_t rate, int delayMs, int seconds = 6) {
  TestFFT fft;
  SipEchoCanceller aec(fft);
  return echoReduction(aec, rate, delayMs, seconds);
}

// A canceller that counts what it is given (and removes nothing)
struct CountingCanceller : SipEchoCancellerBase {
  bool active = false;
  int begins = 0;
  uint32_t rate = 0;
  size_t playedSamples = 0;
  size_t processedSamples = 0;
  bool begin(uint32_t sampleRate) override {
    begins++;
    rate = sampleRate;
    active = true;
    return true;
  }
  void end() override { active = false; }
  bool isActive() const override { return active; }
  void played(const int16_t*, size_t n) override { playedSamples += n; }
  void process(int16_t*, size_t n) override { processedSamples += n; }
};
}  // namespace

TEST_CASE(echo_canceller_removes_the_echo_at_8_and_16_khz) {
  const double at8 = echoReduction(8000, 5);
  const double at16 = echoReduction(16000, 5);
  // the delay of the speaker's and microphone's buffers. (Not a multiple of the block: speexdsp's MDF,
  // and so this one, learns an echo of three single paths that starts at a block's edge more slowly.)
  const double late = echoReduction(8000, 75);
  // the delays of the Hosyond ESP32-S3 board (its I2S buffers): found by the canceller
  const double board8 = echoReduction(8000, 425, 8);
  const double board16 = echoReduction(16000, 195, 8);
  printf("    echo reduced: 8 kHz %.1f dB, 16 kHz %.1f dB, 75 ms delay %.1f dB, 425 ms %.1f dB, 195 ms (16 kHz) %.1f dB\n",
         at8, at16, late, board8, board16);
  CHECK(at8 > 20);
  CHECK(at16 > 20);
  CHECK(late > 20);
  CHECK(board8 > 20);
  CHECK(board16 > 20);
}

TEST_CASE(echo_canceller_finds_the_delay_of_the_echo) {
  std::vector<int16_t> far, mic;
  makeEcho(8000, 300, 4, far, mic);
  TestFFT fft;
  SipEchoCanceller aec(fft);
  CHECK(aec.begin(8000));
  for (size_t f = 0; f + 160 <= far.size(); f += 160) {
    aec.played(&far[f], 160);
    aec.process(&mic[f], 160);
  }
  CHECK(aec.hasDelay());
  // 300 ms are 2400 samples; the filter starts 8 ms (64 samples) before the echo
  printf("    delay found: %u samples\n", (unsigned)aec.delaySamples());
  CHECK(aec.delaySamples() + 64 >= 2400 - 32 && aec.delaySamples() + 64 <= 2400 + 32);
}

TEST_CASE(echo_canceller_uses_the_fft_of_the_sketch_and_reuses_it) {
  // the sketch's FFT (FFTReal here), for a call at 8 kHz, one at 16 kHz and one at 8 kHz again
  audio_tools::AudioRealFFT fft;
  SipEchoCanceller aec(fft);
  const double first = echoReduction(aec, 8000, 5);
  const double wide = echoReduction(aec, 16000, 5);
  const double again = echoReduction(aec, 8000, 5);
  printf("    the sketch's FFTReal: %.1f dB, 16 kHz %.1f dB, again %.1f dB\n", first, wide, again);
  CHECK(first > 20);
  CHECK(wide > 20);
  CHECK(again > 20);
  CHECK(&aec.fft() == &fft);
}

TEST_CASE(media_without_an_echo_canceller_runs_the_call_without_it) {
  // there is no default canceller: turned on without one, the call runs without echo cancellation
  WiFiUDP udpA;
  SipMedia a;
  IPAddress lo(127, 0, 0, 1);
  CHECK(a.echoCanceller() == nullptr);
  CHECK(a.setEchoCancellation(true));
  CHECK(a.begin(udpA, 16030, lo, 16032, SipSdp::PT_PCMU));
  CHECK(!a.isEchoCancelling());
  a.end();
}

TEST_CASE(echo_canceller_passes_the_voice_when_nothing_is_played) {
  TestFFT fft;
  SipEchoCanceller aec(fft);
  CHECK(aec.begin(8000));
  std::vector<int16_t> voice(8000);
  for (size_t i = 0; i < voice.size(); i++) voice[i] = (int16_t)(8000 * sin(2 * M_PI * 300 * i / 8000.0));
  std::vector<int16_t> out = voice;
  for (size_t f = 0; f + 160 <= out.size(); f += 160) aec.process(&out[f], 160);
  // one block (128 samples) later and about as loud
  double in = 0, got = 0;
  for (size_t i = 1000; i < 7000; i++) {
    in += (double)voice[i - 128] * voice[i - 128];
    got += (double)out[i] * out[i];
  }
  CHECK(got > 0.8 * in && got < 1.2 * in);
}

TEST_CASE(media_runs_the_echo_cancellation_when_it_is_turned_on) {
  WiFiUDP udpA, udpB;
  SipMedia a, b;
  IPAddress lo(127, 0, 0, 1);
  TestFFT fft;
  SipEchoCanceller aec(fft);  // MDF, set up as in the sketches
  a.setEchoCanceller(aec);
  CHECK(a.setEchoCancellation(true));
  CHECK(a.begin(udpA, 16020, lo, 16022, SipSdp::PT_PCMU));
  CHECK(b.begin(udpB, 16022, lo, 16020, SipSdp::PT_PCMU));
  CHECK(a.isEchoCancelling());
  CHECK(!b.isEchoCancelling());
  std::vector<uint8_t> pcm(3200);
  for (size_t i = 0; i < pcm.size() / 2; i++) {
    const int16_t v = (int16_t)(8000 * sin(2 * M_PI * 440 * i / 8000.0));
    pcm[2 * i] = (uint8_t)(v & 0xFF);
    pcm[2 * i + 1] = (uint8_t)((v >> 8) & 0xFF);
  }
  TestMemoryInput mic(pcm);
  TestMemoryOutput speaker;
  a.setInput(mic);
  b.setOutput(speaker);
  uint32_t start = millis();
  while (speaker.bytes.size() < pcm.size() && millis() - start < 3000) {
    a.loop();
    b.loop();
    delay(1);
  }
  CHECK(speaker.bytes.size() == pcm.size());
  a.end();
  CHECK(!a.isEchoCancelling());
  b.end();
}

// The LMS filter of arduino-audio-tools, defined by the sketch: the delay of the echo is found by
// SipAlignedEchoCanceller, the filter covers 16 ms after it
TEST_CASE(lms_echo_canceller_removes_the_echo) {
  audio_tools::LMSEchoCancellationStream<int16_t> lms8(Serial), lms16(Serial);  // the stream is not read
  lms8.setMu(1e-10f);
  lms16.setMu(1e-10f);
  SipLMSEchoCanceller<> aec8(lms8, 16), aec16(lms16, 16);
  const double near = echoReduction(aec8, 8000, 5, 8);
  const double late = echoReduction(aec8, 8000, 137, 8);  // the Hosyond board's delay (6 x 128 I2S frames)
  const double at16 = echoReduction(aec16, 16000, 85, 8);
  printf("    LMS echo reduced: 5 ms %.1f dB, 137 ms %.1f dB, 85 ms (16 kHz) %.1f dB\n", near, late, at16);
  CHECK(near > 10);
  CHECK(late > 10);
  CHECK(at16 > 10);
}

TEST_CASE(lms_echo_canceller_finds_the_delay_and_sets_the_filter) {
  std::vector<int16_t> far, mic;
  makeEcho(8000, 300, 4, far, mic);
  audio_tools::LMSEchoCancellationStream<int16_t> lms(Serial, 100);  // its own lag is set to 0
  lms.setMu(1e-10f);
  SipLMSEchoCanceller<> aec(lms, 8);
  CHECK(aec.begin(8000));
  for (size_t f = 0; f + 160 <= far.size(); f += 160) {
    aec.played(&far[f], 160);
    aec.process(&mic[f], 160);
  }
  CHECK(aec.hasDelay());
  CHECK(aec.delaySamples() + 64 >= 2400 - 32 && aec.delaySamples() + 64 <= 2400 + 32);
  aec.end();
  CHECK(!aec.isActive());
}

// The canceller the sketch gives to the media is the one a call uses (from the next call on)
TEST_CASE(media_uses_the_echo_canceller_that_was_set) {
  WiFiUDP udpA, udpB;
  SipMedia a, b;
  IPAddress lo(127, 0, 0, 1);
  CountingCanceller counting;
  a.setEchoCanceller(counting);
  CHECK(a.echoCanceller() == &counting);
  // off: not used
  CHECK(a.begin(udpA, 16040, lo, 16042, SipSdp::PT_PCMU));
  CHECK(!a.isEchoCancelling());
  CHECK(counting.begins == 0);
  a.end();
  CHECK(a.setEchoCancellation(true));
  CHECK(a.begin(udpA, 16040, lo, 16042, SipSdp::PT_PCMU));
  CHECK(b.begin(udpB, 16042, lo, 16040, SipSdp::PT_PCMU));
  CHECK(a.isEchoCancelling());
  CHECK(counting.begins == 1 && counting.rate == 8000);
  std::vector<uint8_t> pcm(3200, 0);
  TestMemoryInput micA(pcm), micB(pcm);
  TestMemoryOutput speakerA, speakerB;
  a.setInput(micA);
  a.setOutput(speakerA);
  b.setInput(micB);
  b.setOutput(speakerB);
  uint32_t start = millis();
  while ((counting.processedSamples < 1600 || counting.playedSamples < 800) && millis() - start < 3000) {
    a.loop();
    b.loop();
    delay(1);
  }
  CHECK(counting.processedSamples >= 1600);  // the microphone's audio went through it
  CHECK(counting.playedSamples >= 800);      // and what was played
  a.end();
  CHECK(!counting.active);
  b.end();
}

#endif  // TINYSIP_USE_ECHO_CANCELLATION

// The jitter buffer: packets that come out of order are played in order
TEST_CASE(media_plays_reordered_packets_in_order) {
  WiFiUDP sender, udpB;
  SipMedia b;
  IPAddress lo(127, 0, 0, 1);
  CHECK(b.begin(udpB, 16032, lo, 16030, SipSdp::PT_PCMU));
  TestMemoryOutput speaker;
  b.setOutput(speaker);
  CHECK(sender.begin(16030));
  // three packets of 160 samples, each with its own level, sent as 2, 1, 3
  const uint16_t order[3] = {2, 1, 3};
  for (uint16_t k : order) {
    uint8_t packet[SipRtp::HEADER_SIZE + 160];
    SipRtpHeader h;
    h.payloadType = SipSdp::PT_PCMU;
    h.sequence = k;
    h.timestamp = 160u * k;
    h.ssrc = 1;
    size_t n = SipRtp::writeHeader(packet, h);
    memset(packet + n, linear2ulaw((int16_t)(1000 * k)), 160);
    sender.beginPacket(lo, 16032);
    sender.write(packet, n + 160);
    sender.endPacket();
  }
  uint32_t start = millis();
  while (speaker.bytes.size() < 3 * 320 && millis() - start < 2000) {
    b.loop();
    delay(1);
  }
  CHECK(speaker.bytes.size() == 3 * 320);
  for (int k = 0; k < 3 && speaker.bytes.size() == 3 * 320; k++) {
    const int16_t v = (int16_t)(speaker.bytes[k * 320] | (speaker.bytes[k * 320 + 1] << 8));
    CHECK(abs(v - 1000 * (k + 1)) < 100);
  }
  sender.stop();
  b.end();
}

#endif  // TINYSIP_HAS_AUDIOTOOLS

// G.722 with the echo cancellation is too slow on the boards: then only G.711 is offered and taken
TEST_CASE(g722_is_not_used_while_the_echo_cancellation_runs) {
#if TINYSIP_USE_G722
  SipClient client;
  client.setG722(true);
  client.setG722WithEchoCancellation(false);  // as on the boards
  CHECK(client.isG722Used());
  CHECK(client.media().setEchoCancellation(true));
  CHECK(client.isG722Used());  // no canceller: the calls run without it
  TestFFT fft;
  SipEchoCanceller aec(fft);
  client.media().setEchoCanceller(aec);
  CHECK(!client.isG722Used());
  client.setG722WithEchoCancellation(true);  // fast enough (the desktop)
  CHECK(client.isG722Used());
  client.setG722WithEchoCancellation(false);
  CHECK(client.media().setEchoCancellation(false));
  CHECK(client.isG722Used());
#endif
}
