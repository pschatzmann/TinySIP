#pragma once
// Small helpers: random values, hex formatting and parameter parsing shared by
// the message, digest and transaction code.

#include <stddef.h>
#include <Arduino.h>
#include <stdint.h>

#include "TinySIP/SipConfig.h"

namespace tinysip {

/// Pseudo random number generator (xorshift32). Seeded from the clock on first use.
inline uint32_t sipRandom32() {
  static uint32_t state = 0;
  if (state == 0) {
    state = 0x9E3779B9u ^ (uint32_t)millis() ^ (uint32_t)(uintptr_t)&state;
    if (state == 0) state = 1;
  }
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

/// Lower case hex representation of v with the given number of digits
inline String sipHex(uint32_t v, uint8_t digits = 8) {
  static const char* hexChars = "0123456789abcdef";
  String s;
  for (int i = digits - 1; i >= 0; i--) {
    s += hexChars[(v >> (i * 4)) & 0xF];
  }
  return s;
}

inline String sipRandomTag() { return sipHex(sipRandom32()); }

/// RFC 3261 magic cookie + random part
inline String sipRandomBranch() {
  return String("z9hG4bK") + sipHex(sipRandom32()) + sipHex(sipRandom32());
}

inline String sipRandomCallId() {
  return sipHex(sipRandom32()) + sipHex(sipRandom32()) + "@tinysip";
}

/// Removes surrounding double quotes
inline String sipUnquote(String v) {
  v.trim();
  if (v.length() >= 2 && v.charAt(0) == '"' && v.charAt(v.length() - 1) == '"') {
    v = v.substring(1, v.length() - 1);
  }
  return v;
}

/// Calls f(token) for every ';' or ',' separated token outside of quotes.
/// Iteration stops as soon as f returns true.
template <typename F>
inline bool sipForEachToken(const String& list, F f) {
  size_t n = list.length();
  size_t start = 0;
  bool quoted = false;
  for (size_t i = 0; i <= n; i++) {
    if (i < n && list.charAt(i) == '"') {
      quoted = !quoted;
      continue;
    }
    if (i == n || (!quoted && (list.charAt(i) == ';' || list.charAt(i) == ','))) {
      String tok = list.substring(start, i);
      tok.trim();
      start = i + 1;
      if (tok.length() > 0 && f(tok)) return true;
    }
  }
  return false;
}

/// Looks up "name=value" in a parameter list (e.g. ";branch=x;rport" or
/// "Digest realm=\"x\", nonce=\"y\""). Names are case insensitive, quotes are removed.
inline bool sipFindParam(const String& list, const char* name, String& value) {
  return sipForEachToken(list, [&](const String& tok) {
    int eq = tok.indexOf('=');
    if (eq <= 0) return false;
    String key = tok.substring(0, eq);
    key.trim();
    if (!key.equalsIgnoreCase(name)) return false;
    value = sipUnquote(tok.substring(eq + 1));
    return true;
  });
}

/// True if the token name is present, with or without a value (e.g. ";rport")
inline bool sipHasParam(const String& list, const char* name) {
  return sipForEachToken(list, [&](const String& tok) {
    int eq = tok.indexOf('=');
    String key = eq < 0 ? tok : tok.substring(0, eq);
    key.trim();
    return key.equalsIgnoreCase(name);
  });
}

/// Parses a decimal number, returns def if the text does not start with a digit
inline long sipToLong(const String& s, long def = -1) {
  String t = s;
  t.trim();
  if (t.length() == 0 || t.charAt(0) < '0' || t.charAt(0) > '9') return def;
  return t.toInt();
}

/// True when the time 'at' has been reached (wrap around safe for millis())
inline bool sipDue(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }

}  // namespace tinysip
