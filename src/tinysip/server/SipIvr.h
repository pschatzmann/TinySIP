#pragma once
// The media of an auto-reply call (the server answers the caller itself):
//
//   caller <--RTP--> [leg A] SipIvr [leg B] <--RTP--> callee
//
// Leg A is the caller's side. Until the callee is connected the recording is played on it
// and the caller's audio is decoded for DTMF key presses. connectCallee() then relays the
// audio of both legs (the same G.711 payload on both). Both legs are UDP sockets owned by the
// sketch; the audio is decoded with the G.711 codec of arduino-audio-tools (see SipRtp.h).

#include <stddef.h>
#include <stdint.h>
#include "tinysip/server/SipDtmf.h"
#include "tinysip/SipSdp.h"

#ifdef TINYSIP_HAS_AUDIOTOOLS

namespace tinysip {

/**
 * @brief The auto reply of the server.
 *
 * The auto reply of the server: it plays the recording (if there is one) to a
 * caller from the trunk, collects the keys of the extension, and relays the
 * audio between the caller and the callee once the callee answers.
 */
class SipIvr {
 public:
  static constexpr size_t FRAME_SAMPLES = 160;  // 20 ms @ 8 kHz
  static constexpr size_t MAX_PACKET = 512;
  static constexpr uint32_t FRAME_MS = 20;

  /// Opens both legs: legA on portA (caller side), legB on portB (callee side)
  bool begin(UDP& legA, uint16_t portA, UDP& legB, uint16_t portB) {
    a_ = &legA;
    b_ = &legB;
    if (!a_->begin(portA) || !b_->begin(portB)) return false;
    portA_ = portA;
    portB_ = portB;
    return true;
  }

  /// The local RTP port of the caller's media.
  uint16_t portA() const { return portA_; }
  /// The RTP payload type of the audio.
  int payloadType() const { return payload_; }
  /// The local RTP port of the callee's media.
  uint16_t portB() const { return portB_; }

  /// The recording played to the caller: 8 kHz, 16 bit mono PCM. The array must stay valid.
  void setGreeting(const int16_t* pcm, size_t samples) {
    greeting_ = pcm;
    greetingSamples_ = samples;
  }

  /// Starts a call: the caller's RTP address and payload type (from its SDP offer)
  void startCaller(IPAddress ip, uint16_t port, int payloadType) {
    callerIp_ = ip;
    callerPort_ = port;
    payload_ = payloadType == SipSdp::PT_PCMA ? SipSdp::PT_PCMA : SipSdp::PT_PCMU;
    bridged_ = false;
    dtmf_.reset();
    greetingPos_ = 0;
    playing_ = false;
    sequence_ = (uint16_t)sipRandom32();
    timestamp_ = sipRandom32();
    ssrc_ = sipRandom32();
    keys_ = 0;
    keysRead_ = 0;
    active_ = true;
  }

  /// Plays the recording on leg A from the beginning
  void playGreeting(uint32_t now) {
    greetingPos_ = 0;
    playing_ = greeting_ != nullptr && greetingSamples_ > 0;
    nextFrameAt_ = now;
  }

  /// True while the recording is played.
  bool isGreetingPlaying() const { return playing_; }

  /// Relays the audio between the caller and the callee at ip:port (its SDP answer)
  void connectCallee(IPAddress ip, uint16_t port) {
    calleeIp_ = ip;
    calleePort_ = port;
    bridged_ = true;
    playing_ = false;
  }

  /// True once the caller is connected to the callee.
  bool isBridged() const { return bridged_; }

  /// Stops the call; the legs stay open for the next call
  void stop() {
    active_ = false;
    bridged_ = false;
    playing_ = false;
  }

  /// True while the auto reply runs.
  bool isActive() const { return active_; }

  /// A key pressed by the caller (0-9, *, #, A-D), in the order they came
  bool hasKey() const { return keysRead_ < keys_; }
  /// Returns the next key the caller pressed, or 0 when none is waiting.
  char takeKey() {
    if (!hasKey()) return 0;
    return keyBuffer_[keysRead_++ % KEY_BUFFER];
  }
  /// Discards the keys waiting to be read.
  void clearKeys() {
    keys_ = 0;
    keysRead_ = 0;
  }

  /// Receives and sends the audio; call from loop() with the time in ms
  void loop(uint32_t now) {
    if (!active_) return;
    receiveCaller();
    receiveCallee();
    if (playing_ && now >= nextFrameAt_) {
      sendGreetingFrame();
      nextFrameAt_ += FRAME_MS;
      if (nextFrameAt_ < now) nextFrameAt_ = now;  // never send a burst after a stall
    }
  }

  /// Audio frames sent to the caller so far.
  uint32_t framesSentToCaller() const { return framesSent_; }
  /// Packets relayed between the two sides so far.
  uint32_t packetsRelayed() const { return relayed_; }

 private:
  static constexpr size_t KEY_BUFFER = 16;

  uint8_t encode(int16_t s) const { return payload_ == SipSdp::PT_PCMA ? linear2alaw(s) : linear2ulaw(s); }
  int16_t decode(uint8_t b) const {
    return payload_ == SipSdp::PT_PCMA ? (int16_t)alaw2linear(b) : (int16_t)ulaw2linear(b);
  }

  /// The next 20 ms of the recording, as one RTP packet to the caller
  void sendGreetingFrame() {
    if (greetingPos_ >= greetingSamples_) {
      playing_ = false;
      return;
    }
    size_t n = greetingSamples_ - greetingPos_;
    if (n > FRAME_SAMPLES) n = FRAME_SAMPLES;
    uint8_t packet[SipRtp::HEADER_SIZE + FRAME_SAMPLES];
    SipRtpHeader h;
    h.payloadType = payload_;
    h.sequence = sequence_;
    h.timestamp = timestamp_;
    h.ssrc = ssrc_;
    size_t len = SipRtp::writeHeader(packet, h);
    for (size_t i = 0; i < n; i++) packet[len + i] = encode(greeting_[greetingPos_ + i]);
    sendTo(*a_, callerIp_, callerPort_, packet, len + n);
    greetingPos_ += n;
    sequence_++;
    timestamp_ += FRAME_SAMPLES;
    framesSent_++;
  }

  static void sendTo(UDP& udp, IPAddress ip, uint16_t port, const uint8_t* data, size_t len) {
    if (udp.beginPacket(ip, port)) {
      udp.write(data, len);
      udp.endPacket();
    }
  }

  /// Reads one datagram; returns its length (0 when none)
  static size_t readPacket(UDP& udp, uint8_t* buf, size_t cap) {
    int size = udp.parsePacket();
    if (size <= 0) return 0;
    size_t total = 0;
    size_t want = (size_t)size < cap ? (size_t)size : cap;
    while (total < want && udp.available() > 0) {
      int r = udp.read(buf + total, want - total);
      if (r <= 0) break;
      total += r;
    }
    udp.flush();
    return total;
  }

  /// Packets of the caller: relayed to the callee, or decoded for DTMF
  void receiveCaller() {
    uint8_t buf[MAX_PACKET];
    for (int k = 0; k < 8; k++) {
      size_t n = readPacket(*a_, buf, MAX_PACKET);
      if (n == 0) break;
      SipRtpHeader h;
      const uint8_t* data = nullptr;
      size_t len = 0;
      if (!SipRtp::parse(buf, n, h, data, len) || h.payloadType != payload_) continue;
      if (bridged_) {
        sendTo(*b_, calleeIp_, calleePort_, buf, n);
        relayed_++;
        continue;
      }
      // in-band DTMF: decode the G.711 samples and look for the tones
      for (size_t i = 0; i < len; i++) {
        char key = 0;
        if (dtmf_.push(decode(data[i]), key)) addKey(key);
      }
    }
  }

  /// Packets of the callee: relayed to the caller
  void receiveCallee() {
    if (!bridged_) return;
    uint8_t buf[MAX_PACKET];
    for (int k = 0; k < 8; k++) {
      size_t n = readPacket(*b_, buf, MAX_PACKET);
      if (n == 0) break;
      sendTo(*a_, callerIp_, callerPort_, buf, n);
      relayed_++;
    }
  }

  void addKey(char key) {
    if (keys_ - keysRead_ >= KEY_BUFFER) return;  // full: the caller pressed too much
    keyBuffer_[keys_++ % KEY_BUFFER] = key;
  }

  UDP* a_ = nullptr;
  UDP* b_ = nullptr;
  uint16_t portA_ = 0;
  uint16_t portB_ = 0;
  const int16_t* greeting_ = nullptr;
  size_t greetingSamples_ = 0;
  size_t greetingPos_ = 0;
  bool playing_ = false;
  bool active_ = false;
  bool bridged_ = false;
  IPAddress callerIp_;
  uint16_t callerPort_ = 0;
  IPAddress calleeIp_;
  uint16_t calleePort_ = 0;
  int payload_ = SipSdp::PT_PCMU;
  uint16_t sequence_ = 0;
  uint32_t timestamp_ = 0;
  uint32_t ssrc_ = 0;
  uint32_t nextFrameAt_ = 0;
  uint32_t framesSent_ = 0;
  uint32_t relayed_ = 0;
  SipDtmf dtmf_;
  char keyBuffer_[KEY_BUFFER] = {};
  size_t keys_ = 0;
  size_t keysRead_ = 0;
};

}  // namespace tinysip

#endif  // TINYSIP_HAS_AUDIOTOOLS
