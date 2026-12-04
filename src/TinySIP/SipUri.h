#pragma once
// SIP URI (RFC 3261 section 19.1): sip:user@host:port;params

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

namespace tinysip {

/**
 * @brief A sip: URI (RFC 3261).
 *
 * A sip: URI (RFC 3261): the scheme, the user, the host, the port and the
 * parameters.  parse() reads the text, make() and toString() build it, and
 * fromHeaderValue() takes the URI out of a From, To or Contact header value.
 */
struct SipUri {
  String scheme = "sip";
  String user;
  String host;
  uint16_t port = 0;  // 0 = not present
  String params;      // including the leading ';' when present

  /// An empty URI.
  SipUri() = default;

  /// Parses "sip:user@host:port;params" (also accepts <...> brackets)
  bool parse(const String& text) {
    String t = text;
    t.trim();
    int lt = t.indexOf('<');
    if (lt >= 0) {
      int gt = t.indexOf('>', lt);
      if (gt < 0) return false;
      t = t.substring(lt + 1, gt);
      t.trim();
    }
    int colon = t.indexOf(':');
    if (colon <= 0) return false;
    scheme = t.substring(0, colon);
    scheme.toLowerCase();
    if (scheme != "sip" && scheme != "sips") return false;
    String rest = t.substring(colon + 1);

    int q = rest.indexOf('?');
    if (q >= 0) rest = rest.substring(0, q);

    int semi = rest.indexOf(';');
    params = "";
    if (semi >= 0) {
      params = rest.substring(semi);
      rest = rest.substring(0, semi);
    }

    int at = rest.indexOf('@');
    user = "";
    String hostPort = rest;
    if (at >= 0) {
      user = rest.substring(0, at);
      hostPort = rest.substring(at + 1);
    }
    // strip a password from user:password
    int userColon = user.indexOf(':');
    if (userColon >= 0) user = user.substring(0, userColon);

    port = 0;
    if (hostPort.startsWith("[")) {  // IPv6 literal
      int rb = hostPort.indexOf(']');
      if (rb < 0) return false;
      host = hostPort.substring(0, rb + 1);
      if (rb + 1 < (int)hostPort.length() && hostPort.charAt(rb + 1) == ':') {
        port = (uint16_t)hostPort.substring(rb + 2).toInt();
      }
    } else {
      int pc = hostPort.indexOf(':');
      if (pc >= 0) {
        host = hostPort.substring(0, pc);
        port = (uint16_t)hostPort.substring(pc + 1).toInt();
      } else {
        host = hostPort;
      }
    }
    return host.length() > 0;
  }

  /// "sip:user@host:port;params"
  String toString() const {
    String s = scheme + ":";
    if (user.length()) s += user + "@";
    s += host;
    if (port) s += ":" + String(port);
    s += params;
    return s;
  }

  /// "host" or "host:port"
  String hostPort() const { return port ? host + ":" + String(port) : host; }

  /// Address of record: "user@host" (no port, no params)
  String aor() const { return user.length() ? user + "@" + host : host; }

  /// Extracts the URI of a header value such as "Alice" <sip:alice@x>;tag=1
  /// (returns the bare URI without <> and header parameters)
  static String fromHeaderValue(const String& value) {
    String v = value;
    v.trim();
    int lt = v.indexOf('<');
    if (lt >= 0) {
      int gt = v.indexOf('>', lt);
      if (gt < 0) return "";
      String u = v.substring(lt + 1, gt);
      u.trim();
      return u;
    }
    int semi = v.indexOf(';');
    if (semi >= 0) v = v.substring(0, semi);
    v.trim();
    return v;
  }

  /// Builds "sip:user@domain" (or "sip:domain" when user is empty)
  static String make(const String& user, const String& host,
                     uint16_t port = 0) {
    SipUri u;
    u.user = user;
    u.host = host;
    u.port = port;
    return u.toString();
  }
};

}  // namespace tinysip
