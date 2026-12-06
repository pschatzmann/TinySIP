#pragma once
// HTTP digest authentication for SIP (RFC 3261 section 22.4, RFC 2617).
// Supports MD5 with qop=auth or no qop.

#include <stddef.h>
#include <stdint.h>
#include <Arduino.h>

#include "TinySIP/SipMD5.h"
#include "TinySIP/SipUtil.h"

namespace tinysip {

/**
 * @brief Fields of a WWW-Authenticate challenge.
 *
 * The fields of a WWW-Authenticate or Proxy-Authenticate challenge (RFC 2617):
 * the realm, the nonce, the opaque value, the algorithm and the qop, as the
 * server or the trunk sent them.
 */
struct SipChallenge {
  String realm;
  String nonce;
  String opaque;
  String qop;  // "auth" when offered, otherwise empty
  String algorithm;
};

/**
 * @brief Fields of an Authorization header.
 *
 * The fields of an Authorization or Proxy-Authorization header (RFC 2617): the
 * user, the realm, the nonce, the URI and the response the client sends back.
 */
struct SipAuthorization {
  String username;
  String realm;
  String nonce;
  String uri;
  String response;
  String qop;
  String nc;
  String cnonce;
  String opaque;
};

/**
 * @brief The user name and the password a client answers a challenge with.
 */
struct SipCredentials {
  String username;
  String password;
};

/**
 * @brief Digest authentication (RFC 2617, MD5).
 *
 * Digest authentication (RFC 2617, MD5): parses a challenge, computes the
 * response from the password, and builds the Authorization header.  A client
 * answers a 401 or 407 with it; the server checks the Authorization of a
 * request.
 */
class SipDigest {
 public:
  /// Parses the value of a WWW-Authenticate / Proxy-Authenticate header
  static bool parseChallenge(const String& value, SipChallenge& c) {
    String v = value;
    v.trim();
    int sp = v.indexOf(' ');
    if (sp > 0 && v.substring(0, sp).equalsIgnoreCase("Digest")) {
      v = v.substring(sp + 1);
    }
    sipFindParam(v, "realm", c.realm);
    sipFindParam(v, "nonce", c.nonce);
    sipFindParam(v, "opaque", c.opaque);
    sipFindParam(v, "algorithm", c.algorithm);
    String qop;
    if (sipFindParam(v, "qop", qop)) {
      c.qop = isAuthOffered(qop) ? "auth" : "";
    }
    return c.nonce.length() > 0;
  }

  /// Parses the value of an Authorization / Proxy-Authorization header
  static bool parseAuthorization(const String& value, SipAuthorization& a) {
    String v = value;
    v.trim();
    int sp = v.indexOf(' ');
    if (sp > 0 && v.substring(0, sp).equalsIgnoreCase("Digest")) {
      v = v.substring(sp + 1);
    }
    sipFindParam(v, "username", a.username);
    sipFindParam(v, "realm", a.realm);
    sipFindParam(v, "nonce", a.nonce);
    sipFindParam(v, "uri", a.uri);
    sipFindParam(v, "response", a.response);
    sipFindParam(v, "qop", a.qop);
    sipFindParam(v, "nc", a.nc);
    sipFindParam(v, "cnonce", a.cnonce);
    sipFindParam(v, "opaque", a.opaque);
    return a.username.length() && a.response.length();
  }

  /// HA1 of RFC 2617: MD5(user:realm:password) as 32 lower-case hex digits. A server can keep it
  /// instead of the password: it checks the digest responses with responseFromHa1().
  static String computeHa1(const String& user, const String& realm, const String& password) {
    return SipMD5::hexDigest(user + ":" + realm + ":" + password);
  }

  /// True when text is an HA1: 32 hex digits
  static bool isHa1(const String& text) {
    if (text.length() != 32) return false;
    for (unsigned i = 0; i < text.length(); i++) {
      const char c = text.charAt(i);
      if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    }
    return true;
  }

  /// RFC 2617 request-digest
  static String computeResponse(const String& user, const String& realm,
                                const String& password, const String& method,
                                const String& uri, const String& nonce,
                                const String& qop, const String& nc,
                                const String& cnonce) {
    return responseFromHa1(computeHa1(user, realm, password), method, uri, nonce, qop, nc, cnonce);
  }

  /// RFC 2617 request-digest from HA1 (see computeHa1())
  static String responseFromHa1(const String& ha1, const String& method, const String& uri,
                                const String& nonce, const String& qop, const String& nc,
                                const String& cnonce) {
    String ha2 = SipMD5::hexDigest(method + ":" + uri);
    if (qop.length()) {
      return SipMD5::hexDigest(ha1 + ":" + nonce + ":" + nc + ":" + cnonce + ":" + qop + ":" + ha2);
    }
    return SipMD5::hexDigest(ha1 + ":" + nonce + ":" + ha2);
  }

  /// Builds the value of an Authorization header answering challenge c
  static String buildAuthorization(const SipCredentials& creds, const SipChallenge& c,
                                   const String& method, const String& uri,
                                   uint32_t nc, const String& cnonce) {
    String ncText = sipHex(nc, 8);
    String response = computeResponse(creds.username, c.realm, creds.password, method, uri,
                                      c.nonce, c.qop, ncText, cnonce);
    String r = "Digest username=\"" + creds.username + "\", realm=\"" + c.realm +
               "\", nonce=\"" + c.nonce + "\", uri=\"" + uri + "\", algorithm=MD5";
    if (c.qop.length()) {
      r += ", qop=auth, nc=" + ncText + ", cnonce=\"" + cnonce + "\"";
    }
    r += ", response=\"" + response + "\"";
    if (c.opaque.length()) r += ", opaque=\"" + c.opaque + "\"";
    return r;
  }

  /// Value of a WWW-Authenticate header for the given realm and nonce
  static String buildChallenge(const String& realm, const String& nonce, bool qopAuth) {
    String r = "Digest realm=\"" + realm + "\", nonce=\"" + nonce + "\", algorithm=MD5";
    if (qopAuth) r += ", qop=\"auth\"";
    return r;
  }

 private:
  static bool isAuthOffered(const String& qopList) {
    bool found = false;
    sipForEachToken(qopList, [&](const String& tok) {
      found = tok.equalsIgnoreCase("auth");
      return found;
    });
    return found;
  }
};

}  // namespace tinysip
