#pragma once
// RTP (RFC 3550) for the audio of a call.
//
// SipRtp      : RTP header build / parse (no dependencies)
// SipMedia    : G.711 (PCMU/PCMA) audio over RTP, using the G.711 codec of
//               arduino-audio-tools (AudioTools/AudioCodecs/CodecG7xx.h). Only
//               compiled when that header is available (define
//               TINYSIP_NO_AUDIOTOOLS to disable it).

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

#if !defined(TINYSIP_NO_AUDIOTOOLS) && __has_include("AudioTools/AudioCodecs/CodecG7xx.h")
#define TINYSIP_HAS_AUDIOTOOLS 1
// only the G.711 codec of arduino-audio-tools (AudioTools.h needs the full core)
#include "AudioTools/AudioCodecs/CodecG7xx.h"

namespace tinysip {

/**
 * @brief G.711 audio over RTP, 20 ms frames.
 *
 * G.711 audio over RTP, one 20 ms frame (160 samples) per packet.  Audio is
 * pulled from a Stream and pushed to a Print, both 16 bit mono PCM at 8 kHz.
 * Call loop() regularly. There is no jitter buffer: each received packet is
 * decoded as it arrives.
 */
class SipMedia {
 public:
  static constexpr size_t FRAME_SAMPLES = 160;  // 20 ms @ 8 kHz
  static constexpr size_t MAX_PACKET = 512;

  /// Opens the RTP socket on localPort and sends to remote
  bool begin(UDP& udp, uint16_t localPort, IPAddress remoteIp, uint16_t remotePort,
             int payloadType) {
    end();
    p_udp = &udp;
    if (!p_udp->begin(localPort)) return false;
    remoteAddress = remoteIp;
    remotePortNumber = remotePort;
    payload = (uint8_t)payloadType;
    sequence = (uint16_t)sipRandom32();
    timestamp = sipRandom32();
    ssrc = sipRandom32();
    frameFill = 0;
    active = true;
    return true;
  }

  /// Sets the stream the outgoing audio is read from.
  void setInput(Stream& in) { p_in = &in; }
  /// Sets the Print the incoming audio is written to.
  void setOutput(Print& out) { p_out = &out; }

  /// Stops the stream.
  void end() {
    if (active && p_udp) p_udp->stop();
    active = false;
  }

  /// True while the stream runs.
  bool isActive() const { return active; }

  /// Sends received audio and reads the microphone; call from loop()
  void loop() {
    if (!active) return;
    receive();
    capture();
  }

  /// Encodes samples and sends one RTP packet
  bool sendSamples(const int16_t* samples, size_t count) {
    if (!active || count == 0 || count > FRAME_SAMPLES) return false;
    uint8_t packet[SipRtp::HEADER_SIZE + FRAME_SAMPLES];
    SipRtpHeader h;
    h.payloadType = payload;
    h.sequence = sequence;
    h.timestamp = timestamp;
    h.ssrc = ssrc;
    size_t n = SipRtp::writeHeader(packet, h);
    for (size_t i = 0; i < count; i++) {
      packet[n + i] = encode(samples[i]);
    }
    bool ok = p_udp->beginPacket(remoteAddress, remotePortNumber);
    if (ok) {
      p_udp->write(packet, n + count);
      ok = p_udp->endPacket();
    }
    sequence++;
    timestamp += count;
    if (ok) sent++;
    return ok;
  }

  /// Packets sent so far.
  uint32_t packetsSent() const { return sent; }
  /// Packets received so far.
  uint32_t packetsReceived() const { return received; }

 private:
  uint8_t encode(int16_t s) const {
    return payload == 8 ? linear2alaw(s) : linear2ulaw(s);
  }

  int16_t decode(uint8_t b) const {
    return payload == 8 ? (int16_t)alaw2linear(b) : (int16_t)ulaw2linear(b);
  }

  void capture() {
    if (!p_in) return;
    // Keep loop() responsive for UI/network tasks: process only a bounded
    // amount of microphone data per invocation.
    for (int frames = 0; frames < 8; ++frames) {
      int avail = p_in->available();
      size_t want = (FRAME_SAMPLES - frameFill) * 2;
      size_t n = avail & ~1;  // whole samples only
      if (n > want) n = want;
      if (n == 0) break;
      size_t got = p_in->readBytes((char*)(frame + frameFill), n);
      frameFill += got / 2;
      if (frameFill == FRAME_SAMPLES) {
        sendSamples(frame, FRAME_SAMPLES);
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
      received++;
      int16_t pcm[MAX_PACKET];
      size_t samples = len < MAX_PACKET ? len : MAX_PACKET;
      for (size_t i = 0; i < samples; i++) pcm[i] = decode(data[i]);
      if (p_out && samples) p_out->write((const uint8_t*)pcm, samples * 2);
    }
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
  int16_t frame[FRAME_SAMPLES];
  size_t frameFill = 0;
  bool active = false;
  uint32_t sent = 0;
  uint32_t received = 0;
};

}  // namespace tinysip
#endif
