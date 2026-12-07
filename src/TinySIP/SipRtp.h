#pragma once
// RTP (RFC 3550) for the audio of a call.
//
// SipRtp      : RTP header build / parse (no dependencies)
// SipMedia    : G.711 (PCMU/PCMA) audio over RTP, using the G.711 codec of
//               arduino-audio-tools, and G.722 (TINYSIP_USE_G722, codec-g722). The packets that
//               come in go through a jitter buffer (SipJitterBuffer); the microphone's audio can go
//               through the echo canceller that the sketch set (setEchoCanceller())
//               before it is sent.

#include <stddef.h>
#include <Arduino.h>
#include <stdint.h>

#include "TinySIP/SipConfig.h"

namespace tinysip {

/**
 * @brief The fixed 12 byte RTP header.
 *
 * The fixed 12 byte header of an RTP packet (RFC 3550): the version, the
 * payload type, the sequence number, the timestamp and the synchronization
 * source.
 */
struct SipRtpHeader {
  uint8_t payloadType = 0;
  bool marker = false;
  uint16_t sequence = 0;
  uint32_t timestamp = 0;
  uint32_t ssrc = 0;
};

/**
 * @brief RTP packet format (RFC 3550).
 *
 * The RTP packet format (RFC 3550): writes the header of an outgoing packet and
 * parses the header of an incoming one.  The streaming of the audio is done by
 * SipMedia.
 */
class SipRtp {
 public:
  static constexpr size_t HEADER_SIZE = 12;

  /// Writes the 12 byte fixed header (version 2, no padding/extension/CSRC)
  static size_t writeHeader(uint8_t* out, const SipRtpHeader& h) {
    out[0] = 0x80;
    out[1] = (uint8_t)((h.marker ? 0x80 : 0x00) | (h.payloadType & 0x7F));
    out[2] = (uint8_t)(h.sequence >> 8);
    out[3] = (uint8_t)(h.sequence);
    out[4] = (uint8_t)(h.timestamp >> 24);
    out[5] = (uint8_t)(h.timestamp >> 16);
    out[6] = (uint8_t)(h.timestamp >> 8);
    out[7] = (uint8_t)(h.timestamp);
    out[8] = (uint8_t)(h.ssrc >> 24);
    out[9] = (uint8_t)(h.ssrc >> 16);
    out[10] = (uint8_t)(h.ssrc >> 8);
    out[11] = (uint8_t)(h.ssrc);
    return HEADER_SIZE;
  }

  /// Parses a packet. payload points into data.
  static bool parse(const uint8_t* data, size_t len, SipRtpHeader& h, const uint8_t*& payload,
                    size_t& payloadLen) {
    if (len < HEADER_SIZE) return false;
    if ((data[0] >> 6) != 2) return false;  // version
    size_t offset = HEADER_SIZE + 4 * (data[0] & 0x0F);  // CSRC list
    if (data[0] & 0x10) {  // header extension
      if (len < offset + 4) return false;
      size_t extWords = ((size_t)data[offset + 2] << 8) | data[offset + 3];
      offset += 4 + 4 * extWords;
    }
    if (offset > len) return false;
    h.marker = (data[1] & 0x80) != 0;
    h.payloadType = data[1] & 0x7F;
    h.sequence = (uint16_t)((data[2] << 8) | data[3]);
    h.timestamp = ((uint32_t)data[4] << 24) | ((uint32_t)data[5] << 16) |
                  ((uint32_t)data[6] << 8) | data[7];
    h.ssrc = ((uint32_t)data[8] << 24) | ((uint32_t)data[9] << 16) |
             ((uint32_t)data[10] << 8) | data[11];
    payload = data + offset;
    payloadLen = len - offset;
    return true;
  }
};

}  // namespace tinysip

#if TINYSIP_USE_AUDIOTOOLS
// RTP audio: TINYSIP_USE_AUDIOTOOLS (SipConfig.h, default 1) needs arduino-audio-tools with codec-g7xx.
// TINYSIP_HAS_AUDIOTOOLS tells the other headers that the audio is there.
#define TINYSIP_HAS_AUDIOTOOLS 1
#if !defined(TINYSIP_ARDUINO_EMULATOR)
// on a board: the Arduino build finds a library by a header at its top, so AudioTools.h comes first
#include <AudioTools.h>
#endif
// the G.711 codec of arduino-audio-tools (on the desktop only it: AudioTools.h needs the full core)
#include "AudioTools/AudioCodecs/CodecG7xx.h"
#if TINYSIP_USE_G722
#include "g722_codec.h"  // codec-g722
#endif
#include "TinySIP/SipSdp.h"
#include "TinySIP/SipJitterBuffer.h"
#include "TinySIP/SipLogger.h"
#include "TinySIP/SipEchoCanceller.h"
#include "AudioTools/Concurrency/LockGuard.h"
#if TINYSIP_USE_AUDIO_TASK
#include "AudioTools/Concurrency/RTOS/MutexRTOS.h"
#include "AudioTools/Concurrency/RTOS/Task.h"
#endif

namespace tinysip {

/**
 * @brief G.711 or G.722 audio over RTP, 20 ms frames.
 *
 * Audio over RTP, one 20 ms frame per packet. Audio is pulled from a Stream and
 * pushed to a Print, both 16 bit mono PCM at sampleRate(): 8 kHz for G.711 (160
 * samples a frame), 16 kHz for G.722 (320 samples a frame, 160 bytes a packet;
 * its RTP clock is 8000 Hz, RFC 3551). The packets wait in a jitter buffer and are
 * played at the pace of the clock.
 *
 * With TINYSIP_USE_AUDIO_TASK (an ESP32) the audio runs in its own task (the Task of
 * arduino-audio-tools), started with the first call: loop() does nothing. Else call
 * loop() regularly. begin(), end() and sendSamples() may be called from any task; the
 * counters and timings may be read from any task while the call runs.
 */
class SipMedia {
 public:
  static constexpr size_t FRAME_SAMPLES = 160;      // 20 ms @ 8 kHz (G.711)
  static constexpr size_t MAX_FRAME_SAMPLES = 320;  // 20 ms @ 16 kHz (G.722)
  static constexpr size_t MAX_PACKET = 512;

  ~SipMedia() {
    {
      audio_tools::LockGuard guard(p_lock);
      stop();
#if TINYSIP_USE_AUDIO_TASK
      task.remove();  // it waits for the lock or sleeps: it does not hold it
#endif
    }
    delete p_lock;
  }

  /// Opens the RTP socket on localPort and sends to remote
  bool begin(UDP& udp, uint16_t localPort, IPAddress remoteIp, uint16_t remotePort,
             int payloadType) {
#if TINYSIP_USE_AUDIO_TASK
    if (!p_lock) p_lock = new audio_tools::MutexRTOS();
#endif
    bool ok;
    {
      audio_tools::LockGuard guard(p_lock);
      ok = start(udp, localPort, remoteIp, remotePort, payloadType);
    }
#if TINYSIP_USE_AUDIO_TASK
    if (ok && !inTask) {
      inTask = task.begin([this]() { taskStep(); });
      if (!inTask) SIP_LOG_WARN("SipMedia", "could not start the audio task: the audio runs in loop()");
    }
#endif
    return ok;
  }

  /// Sets the stream the outgoing audio is read from.
  void setInput(Stream& in) { p_in = &in; }
  /// Sets the Print the incoming audio is written to.
  void setOutput(Print& out) { p_out = &out; }

  /// Stops the stream.
  void end() {
    audio_tools::LockGuard guard(p_lock);
    stop();
  }

  /// True when the audio runs in its own task (TINYSIP_USE_AUDIO_TASK): loop() does nothing
  bool isInTask() const { return inTask; }

  /// The smallest free stack of the audio task so far, in bytes (-1 without the task)
  int taskStackFree() {
#if TINYSIP_USE_AUDIO_TASK
    if (inTask) return static_cast<int>(uxTaskGetStackHighWaterMark(task.getTaskHandle()));
#endif
    return -1;
  }

  /// Echo cancellation of the microphone's audio, from the next call on (off by default), with the
  /// canceller of setEchoCanceller(): without one the calls run without it. False when the library is
  /// built without it (TINYSIP_USE_ECHO_CANCELLATION 0).
  bool setEchoCancellation(bool on) {
#if TINYSIP_USE_ECHO_CANCELLATION
    echoWanted = on;
    return true;
#else
    return !on;
#endif
  }
#if TINYSIP_USE_ECHO_CANCELLATION
  /// The echo canceller of the calls, from the next call on: a SipEchoCanceller (MDF) or a
  /// SipLMSEchoCanceller defined in the sketch (it must live as long as this). There is no default.
  /// Turn the echo cancellation on with setEchoCancellation().
  void setEchoCanceller(SipEchoCancellerBase& canceller) {
    audio_tools::LockGuard guard(p_lock);
    if (p_echo == &canceller) return;
    if (p_echo) p_echo->end();
    p_echo = &canceller;
  }
  /// The echo canceller of the calls (nullptr: none was set)
  SipEchoCancellerBase* echoCanceller() { return p_echo; }
#endif

  /// True when the echo cancellation is turned on
  bool isEchoCancellation() const { return echoWanted; }
  /// True while the echo cancellation runs (in a call, when it was turned on and had the memory)
  bool isEchoCancelling() const {
#if TINYSIP_USE_ECHO_CANCELLATION
    return p_echo != nullptr && p_echo->isActive();
#else
    return false;
#endif
  }

  /// The jitter buffer of the incoming packets (its counters: lost, late, dropped)
  const SipJitterBuffer& jitterBuffer() const { return jitter; }

  /// The sample rate of the audio of the call: 16000 with G.722, else 8000
  uint32_t sampleRate() const { return SipSdp::sampleRateOf(payload); }
  /// The samples of one 20 ms frame
  size_t frameSamples() const { return payload == SipSdp::PT_G722 ? MAX_FRAME_SAMPLES : FRAME_SAMPLES; }

  /// True while the stream runs.
  bool isActive() const { return active; }

  /// Plays the received audio and reads the microphone; call from loop() (nothing to do when the audio
  /// runs in its own task)
  void loop() {
    if (inTask || !active) return;
    step();
  }

  /// The longest time (in microseconds) that a part of loop() took since the call started: reading
  /// the packets, playing (decoding and writing to the speaker), and capturing (reading the
  /// microphone, the echo cancellation, encoding and sending). A part that blocks for long lets the
  /// packets that come meanwhile overflow the network's buffer.
  struct Timing {
    uint32_t receiveUs = 0;
    uint32_t playUs = 0;
    uint32_t captureUs = 0;
    uint64_t busyUs = 0;  // all parts together since the call started: busyUs / the call's time is the CPU share
    void noteReceive(uint32_t us) { receiveUs = us > receiveUs ? us : receiveUs; }
    void notePlay(uint32_t us) { playUs = us > playUs ? us : playUs; }
    void noteCapture(uint32_t us) { captureUs = us > captureUs ? us : captureUs; }
  };
  const Timing& worstTiming() const { return timing; }

  /// Encodes samples (at most one frame) and sends one RTP packet
  bool sendSamples(const int16_t* samples, size_t count) {
    audio_tools::LockGuard guard(p_lock);
    return send(samples, count);
  }

  /// Packets sent so far.
  uint32_t packetsSent() const { return sent; }
  /// Packets received so far.
  uint32_t packetsReceived() const { return received; }
  /// Samples of the microphone skipped because the audio was not served in time
  uint32_t samplesSkipped() const { return skipped; }

 private:
  // Encodes samples (at most one frame) and sends one RTP packet (with the lock)
  bool send(const int16_t* samples, size_t count) {
    if (!active || count == 0 || count > frameSamples()) return false;
    uint8_t packet[SipRtp::HEADER_SIZE + FRAME_SAMPLES];  // a G.711 frame, or a G.722 frame (2 samples a byte)
    SipRtpHeader h;
    h.payloadType = payload;
    h.sequence = sequence;
    h.timestamp = timestamp;
    h.ssrc = ssrc;
    size_t n = SipRtp::writeHeader(packet, h);
    size_t bytes = count;
    uint32_t ticks = count;  // of the 8000 Hz RTP clock
#if TINYSIP_USE_G722
    if (payload == SipSdp::PT_G722) {
      bytes = (size_t)g722_encode(g722Encoder, samples, (int)count, packet + n);
      ticks = count / 2;
    } else
#endif
    {
      for (size_t i = 0; i < count; i++) packet[n + i] = encode(samples[i]);
    }
    bool ok = p_udp->beginPacket(remoteAddress, remotePortNumber);
    if (ok) {
      p_udp->write(packet, n + bytes);
      ok = p_udp->endPacket();
    }
    sequence++;
    timestamp += ticks;
    if (ok) sent++;
    return ok;
  }

  // Starts a call (with the lock)
  bool start(UDP& udp, uint16_t localPort, IPAddress remoteIp, uint16_t remotePort, int payloadType) {
    stop();
#if TINYSIP_USE_G722
    if (payloadType == SipSdp::PT_G722) {
      g722Encoder = g722_encoder_new(64000, G722_DEFAULT);
      g722Decoder = g722_decoder_new(64000, G722_DEFAULT);
      if (!g722Encoder || !g722Decoder) {
        freeCodec();
        return false;
      }
    }
#else
    if (payloadType == SipSdp::PT_G722) return false;  // not built in
#endif
    p_udp = &udp;
    if (!p_udp->begin(localPort)) {
      freeCodec();
      return false;
    }
    remoteAddress = remoteIp;
    remotePortNumber = remotePort;
    payload = (uint8_t)payloadType;
    sequence = (uint16_t)sipRandom32();
    timestamp = sipRandom32();
    ssrc = sipRandom32();
    frameFill = 0;
    jitter.reset();
    concealed = 0;
    hasSource = false;
    micClock = false;
    timing = Timing();
    sent = 0;
    received = 0;
    skipped = 0;
#if TINYSIP_USE_ECHO_CANCELLATION
    if (echoWanted && p_echo == nullptr) {
      SIP_LOG_WARN("SipMedia", "echo cancellation is on, but no echo canceller was set (setEchoCanceller)");
    } else if (echoWanted && !p_echo->begin(sampleRate())) {
      SIP_LOG_WARN("SipMedia", "no memory for the echo cancellation: the call runs without it");
      p_echo->end();
    }
#endif
    active = true;
    return true;
  }

  // Ends the call (with the lock)
  void stop() {
    if (active && p_udp) p_udp->stop();
    active = false;
    freeCodec();
#if TINYSIP_USE_ECHO_CANCELLATION
    if (p_echo) p_echo->end();
#endif
  }

  // One round of the audio: the packets that came, the ones to play, the microphone (with the lock)
  void step() {
    const uint32_t t0 = micros();
    uint32_t t = t0;
    receive();
    uint32_t t2 = micros();
    timing.noteReceive(t2 - t);
    play();
    t = micros();
    timing.notePlay(t - t2);
    capture();
    const uint32_t t3 = micros();
    timing.noteCapture(t3 - t);
    timing.busyUs += t3 - t0;
  }

#if TINYSIP_USE_AUDIO_TASK
  // The audio task: a round every millisecond during a call. It sleeps without the lock, so begin() and
  // end() get it.
  void taskStep() {
    bool ran = false;
    {
      audio_tools::LockGuard guard(p_lock);
      if (active) {
        step();
        ran = true;
      }
    }
    delay(ran ? 1 : 20);
  }
#endif

  uint8_t encode(int16_t s) const {
    return payload == 8 ? linear2alaw(s) : linear2ulaw(s);
  }

  int16_t decode(uint8_t b) const {
    return payload == 8 ? (int16_t)alaw2linear(b) : (int16_t)ulaw2linear(b);
  }

  // Reads the microphone at the pace of the clock: only the audio that has been in its buffer for one
  // frame (20 ms). The available() of an I2S microphone does not say what is in the buffer, and a
  // read of more blocks until the audio is there: then the packets that come meanwhile are lost.
  void capture() {
    if (!p_in) return;
    const uint32_t now = millis();
    if (!micClock) {
      micClock = true;
      micStartMs = now;
      micRead = 0;
    }
    const size_t frameLen = frameSamples();
    uint64_t due = static_cast<uint64_t>(now - micStartMs) * sampleRate() / 1000;
    due = due > frameLen ? due - frameLen : 0;
    if (due > micRead + 4 * frameLen) {  // the audio was not served for long: what is older is skipped
      skipped += static_cast<uint32_t>(due - frameLen - micRead);
      micRead = due - frameLen;
    }
    // in the audio task a round comes every millisecond: one frame a round lets the playing in between
    // (with the echo cancellation a G.722 frame takes about 13 ms on an ESP32-S3)
    const uint64_t until = micRead + (inTask ? 1 : 4) * frameLen;
    for (int reads = 0; reads < 16 && micRead < due && micRead < until; ++reads) {
      int avail = p_in->available();
      size_t want = (frameLen - frameFill) * 2;
      size_t n = avail & ~1;  // whole samples only
      if (n > want) n = want;
      const size_t allowed = static_cast<size_t>((due < until ? due : until) - micRead) * 2;
      if (n > allowed) n = allowed;
      if (n == 0) break;
      size_t got = p_in->readBytes((char*)(frame + frameFill), n);
      micRead += got / 2;
#if TINYSIP_USE_ECHO_CANCELLATION
      if (p_echo && p_echo->isActive()) p_echo->process(frame + frameFill, got / 2);
#endif
      frameFill += got / 2;
      if (frameFill == frameLen) {
        send(frame, frameFill);
        frameFill = 0;
      }
      if (got < n) break;
    }
  }

  void receive() {
    for (int k = 0; k < 8; k++) {
      int size = p_udp->parsePacket();
      if (size <= 0) break;
      uint8_t buf[MAX_PACKET];
      size_t cap = (size_t)size < MAX_PACKET ? (size_t)size : MAX_PACKET;
      size_t total = 0;
      while (total < cap && p_udp->available() > 0) {
        int r = p_udp->read(buf + total, cap - total);
        if (r <= 0) break;
        total += r;
      }
      p_udp->flush();
      SipRtpHeader h;
      const uint8_t* data = nullptr;
      size_t len = 0;
      if (!SipRtp::parse(buf, total, h, data, len)) continue;
      if (h.payloadType != payload) continue;
      const uint32_t now = millis();
      // one sender: another one (a new SSRC) is taken when the first has been silent for 200 ms
      if (hasSource && h.ssrc != source && now - lastFromSource < 200) continue;
      if (!hasSource || h.ssrc != source) jitter.reset();
      hasSource = true;
      source = h.ssrc;
      lastFromSource = now;
      received++;
      jitter.push(h.sequence, data, len, now);
    }
  }

  // Decodes the packets whose time has come and writes them to the speaker
  void play() {
    jitter.playout(millis(), [this](const uint8_t* data, size_t len) {
      const size_t samples = payload == SipSdp::PT_G722 ? 2 * len : len;
      if (samples > sizeof(pcm) / sizeof(pcm[0])) return;
      if (data) {
#if TINYSIP_USE_G722
        if (payload == SipSdp::PT_G722) {
          g722_decode(g722Decoder, data, (int)len, pcm);  // 2 samples a byte
        } else
#endif
        {
          for (size_t i = 0; i < len; i++) pcm[i] = decode(data[i]);
        }
        concealed = 0;
      } else {
        // a lost packet: the one before it once more, at half the volume, then silence
        const bool repeat = concealed++ == 0 && lastSamples == samples;
        for (size_t i = 0; i < samples; i++) pcm[i] = repeat ? (int16_t)(pcm[i] / 2) : 0;
      }
      lastSamples = samples;
      if (p_out) p_out->write((const uint8_t*)pcm, samples * 2);
#if TINYSIP_USE_ECHO_CANCELLATION
      if (p_echo && p_echo->isActive()) p_echo->played(pcm, samples);
#endif
    });
  }

  UDP* p_udp = nullptr;
  Stream* p_in = nullptr;
  Print* p_out = nullptr;
  IPAddress remoteAddress;
  uint16_t remotePortNumber = 0;
  uint8_t payload = 0;
  uint16_t sequence = 0;
  uint32_t timestamp = 0;
  uint32_t ssrc = 0;
  int16_t frame[MAX_FRAME_SAMPLES];
  size_t frameFill = 0;
  int16_t pcm[2 * SipJitterBuffer::kSlotBytes];  // a decoded packet (G.722: 2 samples a byte)
  size_t lastSamples = 0;
  uint32_t concealed = 0;  // lost packets in a row
  SipJitterBuffer jitter;
  Timing timing;
  bool micClock = false;  // the pace of the microphone: the audio read since micStartMs
  uint32_t micStartMs = 0;
  uint64_t micRead = 0;
  bool hasSource = false;  // the SSRC of the packets that are played
  uint32_t source = 0;
  uint32_t lastFromSource = 0;
  bool echoWanted = false;
#if TINYSIP_USE_ECHO_CANCELLATION
  SipEchoCancellerBase* p_echo = nullptr;  // the one of the calls (setEchoCanceller)
#endif
#if TINYSIP_USE_G722
  G722_ENC_CTX* g722Encoder = nullptr;
  G722_DEC_CTX* g722Decoder = nullptr;
#endif

  void freeCodec() {
#if TINYSIP_USE_G722
    if (g722Encoder) g722_encoder_destroy(g722Encoder);
    if (g722Decoder) g722_decoder_destroy(g722Decoder);
    g722Encoder = nullptr;
    g722Decoder = nullptr;
#endif
  }
  volatile bool active = false;
  bool inTask = false;  // the audio runs in the audio task
  audio_tools::MutexBase* p_lock = nullptr;  // with the audio task: between it and the callers
#if TINYSIP_USE_AUDIO_TASK
  audio_tools::Task task{"sip-audio", TINYSIP_AUDIO_TASK_STACK, TINYSIP_AUDIO_TASK_PRIORITY,
                         TINYSIP_AUDIO_TASK_CORE};
#endif
  uint32_t sent = 0;
  uint32_t received = 0;
  uint32_t skipped = 0;
};

}  // namespace tinysip
#endif
