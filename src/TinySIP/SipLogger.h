#pragma once
// Logging for TinySIP.
//
//   SipLogger::logger  - the one static logger object (level and output)
//   SIP_LOG_ERROR(tag, msg), SIP_LOG_WARN, SIP_LOG_INFO, SIP_LOG_DEBUG, SIP_LOG_TRACE
//
// The level check happens before the message is built, so disabled levels cost
// almost nothing. Default output is Serial, default level is Info (see
// TINYSIP_LOG_LEVEL in SipConfig.h).
//
//   tinysip::SipLogger::logger.setLevel(tinysip::SipLogLevel::Debug);
//   tinysip::SipLogger::logger.setOutput(Serial1);   // any Print

#include <Arduino.h>
#include <stdint.h>

#include "TinySIP/SipConfig.h"

namespace tinysip {

enum class SipLogLevel : uint8_t {
  Off = 0,
  Error = 1,  // something failed (a request could not be processed)
  Warn = 2,   // something unexpected, the protocol still goes on
  Info = 3,   // registrations, calls, routing decisions
  Debug = 4,  // every message and transaction event
  Trace = 5,  // everything including timers and retransmissions
};

/**
 * @brief The log of the library: level and output.
 *
 * The log of the library: a level, an output (a Print, Serial by default) and
 * the messages written by the SIP_LOG_* macros.  A message below the level is
 * skipped. The default level is TINYSIP_LOG_LEVEL (SipConfig.h).
 */
class SipLogger {
 public:
  /// The one logger used by all TinySIP classes
  static SipLogger logger;

  /// Sets the least severe level that is printed.
  void setLevel(SipLogLevel l) { level_ = l; }
  /// The current level.
  SipLogLevel level() const { return level_; }

  /// Destination of the log lines; the default (nullptr) is Serial
  void setOutput(Print& p) { out_ = &p; }
  /// Sets the Print that receives the messages (nullptr: none).
  void setOutput(Print* p) { out_ = p; }

  /// True when messages of level l are printed.
  bool isEnabled(SipLogLevel l) const {
    return l != SipLogLevel::Off && (uint8_t)l <= (uint8_t)level_;
  }

  /// Writes "[LEVEL] tag: message" when the level is enabled
  void write(SipLogLevel l, const char* tag, const String& message) {
    if (!isEnabled(l)) return;
    Print& o = out_ ? *out_ : Serial;
    o.print("[");
    o.print(name(l));
    o.print("] ");
    o.print(tag);
    o.print(": ");
    o.println(message);
  }

  /// The printable name of a level.
  static const char* name(SipLogLevel l) {
    switch (l) {
      case SipLogLevel::Error: return "ERROR";
      case SipLogLevel::Warn: return "WARN ";
      case SipLogLevel::Info: return "INFO ";
      case SipLogLevel::Debug: return "DEBUG";
      case SipLogLevel::Trace: return "TRACE";
      default: return "OFF  ";
    }
  }

 private:
  SipLogLevel level_ = (SipLogLevel)TINYSIP_LOG_LEVEL;
  Print* out_ = nullptr;
};

// Defined once for the whole program (C++17 inline static member)
inline SipLogger SipLogger::logger;

}  // namespace tinysip

#define SIP_LOG(lvl, tag, msg)                                                     \
  do {                                                                             \
    if (::tinysip::SipLogger::logger.isEnabled(lvl)) {                             \
      ::tinysip::SipLogger::logger.write(lvl, tag, msg);                           \
    }                                                                              \
  } while (0)

#define SIP_LOG_ERROR(tag, msg) SIP_LOG(::tinysip::SipLogLevel::Error, tag, msg)
#define SIP_LOG_WARN(tag, msg) SIP_LOG(::tinysip::SipLogLevel::Warn, tag, msg)
#define SIP_LOG_INFO(tag, msg) SIP_LOG(::tinysip::SipLogLevel::Info, tag, msg)
#define SIP_LOG_DEBUG(tag, msg) SIP_LOG(::tinysip::SipLogLevel::Debug, tag, msg)
#define SIP_LOG_TRACE(tag, msg) SIP_LOG(::tinysip::SipLogLevel::Trace, tag, msg)
