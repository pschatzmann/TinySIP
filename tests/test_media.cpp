// G.711 audio over RTP between two SipMedia endpoints on the loopback interface.
// Only built when arduino-audio-tools is available (SipRtp.h defines TINYSIP_HAS_AUDIOTOOLS).

#include "TestHarness.h"
#include "TinySIP.h"
#include "TinySIP/server/SipRecording.h"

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

#endif  // TINYSIP_HAS_AUDIOTOOLS
