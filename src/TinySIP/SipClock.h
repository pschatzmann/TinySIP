#pragma once
// SipClock: the time of day for the times of the text messages (the phone's list, the server's
// expiry of stored messages). Seconds since 1970 (UTC), 0 while the time is not known.
//
// On the ESP32 the clock is set by NTP: begin() starts it (configTime() with TINYSIP_NTP_SERVER) once
// the Wi-Fi is connected; Telephone and SipServer call it. On the desktop the system clock is used. A
// host that sets the clock itself (e.g. TinyOS with its NTP service) turns the start off with
// setNtpServer(nullptr): time() is read all the same. setClock() replaces the clock (e.g. in tests).

#include <stdint.h>
#include <time.h>
#include <Arduino.h>

#include "TinySIP/SipConfig.h"
#include "TinySIP/SipLogger.h"

namespace tinysip {

/**
 * @brief The time of day of TinySIP: seconds since 1970, 0 while it is not known
 */
class SipClock {
 public:
  /// A clock: seconds since 1970, 0 while not known
  using Clock = uint32_t (*)();

  /// The time now: seconds since 1970 (UTC), 0 while the clock is not set
  static uint32_t now() {
    if (clockRef() != nullptr) return clockRef()();
    const time_t t = ::time(nullptr);
    return t > kClockSet ? static_cast<uint32_t>(t) : 0;  // before 2020: the clock was not set
  }

  /// True when the time is known
  static bool isSet() { return now() != 0; }

  /// Replaces the clock (nullptr: time(), the default)
  static void setClock(Clock clock) { clockRef() = clock; }

  /// The NTP server that begin() asks (default TINYSIP_NTP_SERVER); nullptr or "" turns the start off,
  /// for a host that sets the clock itself. Call before begin().
  static void setNtpServer(const char* server) { serverRef() = server; }

  /// Starts NTP once (ESP32): call when the Wi-Fi is connected. Nothing happens when the clock is set
  /// already, on the desktop, or without an NTP server.
  static void begin() {
    if (startedRef()) return;
    startedRef() = true;
    const char* server = serverRef();
    if (server == nullptr || server[0] == 0 || clockRef() != nullptr || isSet()) return;
#if defined(ESP32)
    configTime(0, 0, server);  // UTC: the times are shown as "how long ago"
    SIP_LOG_INFO("SipClock", String("time from ") + server);
#endif
  }

 protected:
  static constexpr time_t kClockSet = 1577836800;  // 2020-01-01

  static Clock& clockRef() {
    static Clock clock = nullptr;
    return clock;
  }
  static const char*& serverRef() {
    static const char* server = TINYSIP_NTP_SERVER;
    return server;
  }
  static bool& startedRef() {
    static bool started = false;
    return started;
  }
};

}  // namespace tinysip
