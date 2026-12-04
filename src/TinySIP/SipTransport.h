#pragma once
// SIP over UDP: wraps an Arduino UDP object (WiFiUDP, EthernetUDP, the
// Arduino-Emulator UDP, ...).

#include "TinySIP/SipLogger.h"
#include <stddef.h>
#include <stdint.h>
#include <Arduino.h>

#include "TinySIP/SipConfig.h"
#include "TinySIP/SipMessage.h"

namespace tinysip {

/**
 * @brief Sends and receives SIP over UDP.
 *
 * Sends and receives SIP datagrams over a UDP socket: begin() opens the port,
 * send() writes a message or a text to an address, and receive() reads one
 * datagram.
 */
class SipTransport {
 public:
  /// Opens the socket on port
  bool begin(UDP& udp, uint16_t port) {
    p_udp = &udp;
    return p_udp->begin(port) != 0;
  }

  /// Closes the socket.
  void end() {
    if (p_udp) p_udp->stop();
    p_udp = nullptr;
  }

  /// True while the socket is open.
  bool isOpen() const { return p_udp != nullptr; }

  /// Sends the text data to ip:port; false on failure.
  bool send(const IPAddress& ip, uint16_t port, const String& data) {
    if (!p_udp) return false;
    if (!p_udp->beginPacket(ip, port)) return false;
    p_udp->write((const uint8_t*)data.c_str(), data.length());
    return p_udp->endPacket() != 0;
  }

  /// Serializes msg and sends it to ip:port; false on failure.
  bool send(const IPAddress& ip, uint16_t port, const SipMessage& msg) {
    return send(ip, port, msg.serialize());
  }

  /// Reads one datagram if available. Returns true when it is a SIP message.
  bool receive(SipMessage& msg, IPAddress& ip, uint16_t& port) {
    if (!p_udp) return false;
    int size = p_udp->parsePacket();
    if (size <= 0) return false;
    ip = p_udp->remoteIP();
    port = p_udp->remotePort();
    size_t cap = (size_t)size < TINYSIP_MAX_MESSAGE_SIZE ? (size_t)size : TINYSIP_MAX_MESSAGE_SIZE;
    size_t total = 0;
    while (total < cap && p_udp->available() > 0) {
      int r = p_udp->read((unsigned char*)rx + total, cap - total);
      if (r <= 0) break;
      total += (size_t)r;
    }
    p_udp->flush();
    if ((size_t)size > TINYSIP_MAX_MESSAGE_SIZE) {
      SIP_LOG_ERROR("SipTransport", "datagram larger than TINYSIP_MAX_MESSAGE_SIZE, dropped");
      return false;
    }
    if (!SipMessage::parse((const uint8_t*)rx, total, msg)) {
      SIP_LOG_WARN("SipTransport", "not a SIP message from " + ip.toString() + ":" + String(port) + ", dropped");
      return false;
    }
    SIP_LOG_TRACE("SipTransport", "received " + String(total) + " bytes from " + ip.toString() + ":" + String(port));
    return true;
  }

 private:
  UDP* p_udp = nullptr;
  char rx[TINYSIP_MAX_MESSAGE_SIZE];
};

}  // namespace tinysip
