#pragma once
// Minimal SDP (RFC 4566) for audio offers and answers: one m=audio line with
// G.711 (PCMU = 0, PCMA = 8).

#include <stddef.h>
#include <Arduino.h>
#include <stdint.h>

#include "tinysip/SipUtil.h"

namespace tinysip {

/**
 * @brief What a remote SDP says about the audio.
 *
 * What a remote session description (SDP) says about the audio: the address and
 * the port of the RTP stream, and the codec (payload type) chosen for the call.
 */
struct SipSdpInfo {
  bool valid = false;
  String address;          // connection address (c=)
  uint16_t audioPort = 0;  // m=audio port
  int payloadType = -1;    // selected payload (0 PCMU, 8 PCMA), -1 if none
};

/**
 * @brief Builds and reads the SDP body (G.711).
 *
 * Builds the SDP body of an offer (offer()) or an answer (answer()), and reads
 * one (parse()): the audio address, the RTP port and the G.711 codec, PCMU or
 * PCMA.
 */
class SipSdp {
 public:
  static constexpr uint8_t PT_PCMU = 0;
  static constexpr uint8_t PT_PCMA = 8;

  /// Session description offering PCMU and PCMA
  static String offer(const String& localAddress, uint16_t rtpPort) {
    String id = String(sipRandom32() % 100000);
    String s = "v=0\r\n";
    s += "o=- " + id + " " + id + " IN IP4 " + localAddress + "\r\n";
    s += "s=TinySIP\r\n";
    s += "c=IN IP4 " + localAddress + "\r\n";
    s += "t=0 0\r\n";
    s += "m=audio " + String(rtpPort) + " RTP/AVP 0 8\r\n";
    s += "a=rtpmap:0 PCMU/8000\r\n";
    s += "a=rtpmap:8 PCMA/8000\r\n";
    s += "a=ptime:20\r\n";
    s += "a=sendrecv\r\n";
    return s;
  }

  /// Session description answering with one selected payload
  static String answer(const String& localAddress, uint16_t rtpPort, int payloadType) {
    String id = String(sipRandom32() % 100000);
    String codec = payloadType == PT_PCMA ? "PCMA/8000" : "PCMU/8000";
    String pt = String(payloadType);
    String s = "v=0\r\n";
    s += "o=- " + id + " " + id + " IN IP4 " + localAddress + "\r\n";
    s += "s=TinySIP\r\n";
    s += "c=IN IP4 " + localAddress + "\r\n";
    s += "t=0 0\r\n";
    s += "m=audio " + String(rtpPort) + " RTP/AVP " + pt + "\r\n";
    s += "a=rtpmap:" + pt + " " + codec + "\r\n";
    s += "a=ptime:20\r\n";
    s += "a=sendrecv\r\n";
    return s;
  }

  /// Parses an SDP body and selects the first G.711 payload we support
  /// (PCMU is preferred over PCMA when both are offered)
  static SipSdpInfo parse(const String& body) {
    SipSdpInfo info;
    int pos = 0;
    String sessionAddress;
    while (pos < (int)body.length()) {
      int eol = body.indexOf('\n', pos);
      if (eol < 0) eol = body.length();
      String line = body.substring(pos, eol);
      pos = eol + 1;
      line.trim();
      if (line.startsWith("c=IN IP4 ")) {
        String addr = line.substring(9);
        addr.trim();
        int slash = addr.indexOf('/');
        if (slash >= 0) addr = addr.substring(0, slash);
        if (info.address.length() == 0) info.address = addr;
      } else if (line.startsWith("m=audio ")) {
        // m=audio <port> <proto> <fmt> ...
        String rest = line.substring(8);
        int sp = rest.indexOf(' ');
        if (sp <= 0) continue;
        long port = sipToLong(rest.substring(0, sp), 0);
        String afterPort = rest.substring(sp + 1);
        int sp2 = afterPort.indexOf(' ');
        if (sp2 < 0) continue;
        String fmts = afterPort.substring(sp2 + 1);
        info.audioPort = (uint16_t)port;
        info.payloadType = selectPayload(fmts);
        info.valid = info.payloadType >= 0;
        // the rest of the description belongs to the audio media
        break;
      }
    }
    return info;
  }

 private:
  static int selectPayload(const String& fmts) {
    bool pcmu = false, pcma = false;
    String list = fmts;
    list.trim();
    int start = 0;
    while (start <= (int)list.length()) {
      int sp = list.indexOf(' ', start);
      if (sp < 0) sp = list.length();
      String f = list.substring(start, sp);
      f.trim();
      if (f == "0") pcmu = true;
      if (f == "8") pcma = true;
      start = sp + 1;
    }
    if (pcmu) return PT_PCMU;
    if (pcma) return PT_PCMA;
    return -1;
  }
};

}  // namespace tinysip
