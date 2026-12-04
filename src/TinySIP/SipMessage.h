#pragma once
// SIP request / response message (RFC 3261 section 7): parsing, serialization
// and header handling.

#include "TinySIP/SipLogger.h"
#include <stddef.h>
#include <Arduino.h>
#include <stdint.h>

#include "TinySIP/SipConfig.h"
#include "TinySIP/SipUri.h"
#include "TinySIP/SipUtil.h"

namespace tinysip {

/**
 * @brief One header of a SIP message.
 *
 * One header of a SIP message: its name and its value, as they are written in
 * the text.
 */
struct SipHeader {
  String name;
  String value;
};

/**
 * @brief A SIP request or response.
 *
 * A SIP request or response: the start line, the headers in order, and the
 * body.  parse() reads the text of a received message and serialize() writes a
 * message to send. The helpers (callId(), fromTag(), topViaBranch(), ...) read
 * the common headers.
 */
class SipMessage {
 public:
  bool isRequest = true;
  String method;      // requests
  String requestUri;  // requests
  int statusCode = 0;  // responses
  String reason;       // responses

  SipHeader headers[TINYSIP_MAX_HEADERS];
  size_t headerCount = 0;
  String body;

  // ----------------------------------------------------------------- builders

  /// New request with Max-Forwards set
  static SipMessage makeRequest(const String& method, const String& uri) {
    SipMessage m;
    m.isRequest = true;
    m.method = method;
    m.requestUri = uri;
    m.addHeader("Max-Forwards", "70");
    return m;
  }

  /// Response to req: copies Via (all), From, To, Call-ID and CSeq
  static SipMessage makeResponse(const SipMessage& req, int code, const String& reason = "") {
    SipMessage r;
    r.isRequest = false;
    r.statusCode = code;
    r.reason = reason.length() ? reason : String(statusText(code));
    for (size_t i = 0; i < req.headerCount; i++) {
      const String& n = req.headers[i].name;
      if (n.equalsIgnoreCase("Via") || n.equalsIgnoreCase("From") ||
          n.equalsIgnoreCase("To") || n.equalsIgnoreCase("Call-ID") ||
          n.equalsIgnoreCase("CSeq")) {
        r.addHeader(n, req.headers[i].value);
      }
    }
    return r;
  }

  /// The reason phrase of a status code, e.g. 200 gives OK.
  static const char* statusText(int code) {
    switch (code) {
      case 100: return "Trying";
      case 180: return "Ringing";
      case 183: return "Session Progress";
      case 200: return "OK";
      case 202: return "Accepted";
      case 301: return "Moved Permanently";
      case 302: return "Moved Temporarily";
      case 400: return "Bad Request";
      case 401: return "Unauthorized";
      case 403: return "Forbidden";
      case 404: return "Not Found";
      case 405: return "Method Not Allowed";
      case 407: return "Proxy Authentication Required";
      case 408: return "Request Timeout";
      case 480: return "Temporarily Unavailable";
      case 481: return "Call/Transaction Does Not Exist";
      case 483: return "Too Many Hops";
      case 486: return "Busy Here";
      case 487: return "Request Terminated";
      case 488: return "Not Acceptable Here";
      case 500: return "Server Internal Error";
      case 501: return "Not Implemented";
      case 503: return "Service Unavailable";
      case 603: return "Decline";
      default: return "Unknown";
    }
  }

  // ------------------------------------------------------------ header access

  /// Expands the RFC 3261 compact header forms
  static String canonicalName(const String& name) {
    if (name.length() == 1) {
      switch (name.charAt(0) | 0x20) {
        case 'v': return "Via";
        case 'f': return "From";
        case 't': return "To";
        case 'i': return "Call-ID";
        case 'm': return "Contact";
        case 'l': return "Content-Length";
        case 'c': return "Content-Type";
        case 'k': return "Supported";
        case 's': return "Subject";
        case 'e': return "Content-Encoding";
        default: break;
      }
    }
    return name;
  }

  /// Appends a header; false when the header table is full.
  bool addHeader(const String& name, const String& value) {
    if (headerCount >= TINYSIP_MAX_HEADERS) {
      SIP_LOG_ERROR("SipMessage", "too many headers, header dropped");
      return false;
    }
    headers[headerCount].name = canonicalName(name);
    headers[headerCount].value = value;
    headerCount++;
    return true;
  }

  /// Inserts a header before all others (used for the top Via)
  bool prependHeader(const String& name, const String& value) {
    if (headerCount >= TINYSIP_MAX_HEADERS) return false;
    for (size_t i = headerCount; i > 0; i--) headers[i] = headers[i - 1];
    headers[0].name = canonicalName(name);
    headers[0].value = value;
    headerCount++;
    return true;
  }

  /// Replaces the first occurrence of name or adds it
  void setHeader(const String& name, const String& value) {
    int idx = indexOf(name, 0);
    if (idx >= 0) {
      headers[idx].value = value;
    } else {
      addHeader(name, value);
    }
  }

  /// Index of the n-th (0 based) header with that name, -1 if none
  int indexOf(const String& name, size_t nth = 0) const {
    String n = canonicalName(name);
    size_t seen = 0;
    for (size_t i = 0; i < headerCount; i++) {
      if (headers[i].name.equalsIgnoreCase(n)) {
        if (seen == nth) return (int)i;
        seen++;
      }
    }
    return -1;
  }

  /// True when a header with this name exists.
  bool hasHeader(const String& name) const { return indexOf(name) >= 0; }

  /// The number of headers with this name.
  size_t countHeader(const String& name) const {
    size_t c = 0;
    String n = canonicalName(name);
    for (size_t i = 0; i < headerCount; i++) {
      if (headers[i].name.equalsIgnoreCase(n)) c++;
    }
    return c;
  }

  /// Value of the n-th header with that name ("" if missing)
  String header(const String& name, size_t nth = 0) const {
    int idx = indexOf(name, nth);
    return idx >= 0 ? headers[idx].value : String();
  }

  /// Removes the n-th header with that name
  void removeHeader(const String& name, size_t nth = 0) {
    int idx = indexOf(name, nth);
    if (idx < 0) return;
    for (size_t i = idx; i + 1 < headerCount; i++) headers[i] = headers[i + 1];
    headerCount--;
  }

  /// Removes every header with this name.
  void removeAllHeaders(const String& name) {
    while (hasHeader(name)) removeHeader(name);
  }

  // ------------------------------------------------------- common accessors

  /// True for a response (not a request).
  bool isResponse() const { return !isRequest; }

  /// The Call-ID header.
  String callId() const { return header("Call-ID"); }

  /// The CSeq number, -1 if missing
  long cseqNumber() const {
    String v = header("CSeq");
    return sipToLong(v, -1);
  }

  /// The method of the CSeq header, e.g. INVITE.
  String cseqMethod() const {
    String v = header("CSeq");
    v.trim();
    int sp = v.indexOf(' ');
    if (sp < 0) return "";
    String m = v.substring(sp + 1);
    m.trim();
    return m;
  }

  /// Branch of the top Via (the transaction key)
  String topViaBranch() const {
    String b;
    sipFindParam(header("Via"), "branch", b);
    return b;
  }

  /// The tag parameter of the From header.
  String fromTag() const { return tagOf(header("From")); }
  /// The tag parameter of the To header.
  String toTag() const { return tagOf(header("To")); }
  /// The URI of the From header.
  String fromUri() const { return SipUri::fromHeaderValue(header("From")); }
  /// The URI of the To header.
  String toUri() const { return SipUri::fromHeaderValue(header("To")); }
  /// The URI of the Contact header.
  String contactUri() const { return SipUri::fromHeaderValue(header("Contact")); }

  /// Adds ";tag=" to the To header when it has no tag yet
  void addToTag(const String& tag) {
    int idx = indexOf("To");
    if (idx < 0 || toTag().length()) return;
    headers[idx].value += ";tag=" + tag;
  }

  /// The tag parameter of a From or To header value.
  static String tagOf(const String& headerValue) {
    String v = headerValue;
    int gt = v.indexOf('>');
    if (gt >= 0) v = v.substring(gt + 1);
    String tag;
    sipFindParam(v, "tag", tag);
    return tag;
  }

  // -------------------------------------------------------- serialization

  /// The message as text, ready to send.
  String serialize() const {
    String out;
    out.reserve(256 + body.length());
    if (isRequest) {
      out = method + " " + requestUri + " SIP/2.0\r\n";
    } else {
      out = "SIP/2.0 " + String(statusCode) + " " + reason + "\r\n";
    }
    for (size_t i = 0; i < headerCount; i++) {
      if (headers[i].name.equalsIgnoreCase("Content-Length")) continue;
      out += headers[i].name + ": " + headers[i].value + "\r\n";
    }
    out += "Content-Length: " + String(body.length()) + "\r\n\r\n";
    out += body;
    return out;
  }

  /// Parses a complete datagram. Returns false if it is not a SIP message.
  static bool parse(const uint8_t* data, size_t len, SipMessage& msg) {
    String text;
    text.reserve(len);
    for (size_t i = 0; i < len; i++) text += (char)data[i];
    return parse(text, msg);
  }

  /// Parses the text (the start line, the headers and the body) into msg; false when it is not a SIP message.
  static bool parse(const String& text, SipMessage& msg) {
    msg = SipMessage();
    int headerEnd = text.indexOf("\r\n\r\n");
    size_t sepLen = 4;
    if (headerEnd < 0) {
      headerEnd = text.indexOf("\n\n");
      sepLen = 2;
    }
    String head = headerEnd < 0 ? text : text.substring(0, headerEnd);
    String body = headerEnd < 0 ? String() : text.substring(headerEnd + sepLen);

    int pos = 0;
    bool first = true;
    while (pos < (int)head.length()) {
      int eol = head.indexOf('\n', pos);
      if (eol < 0) eol = head.length();
      String line = head.substring(pos, eol);
      pos = eol + 1;
      if (line.endsWith("\r")) line = line.substring(0, line.length() - 1);

      if (first) {
        first = false;
        if (!parseStartLine(line, msg)) return false;
        continue;
      }
      if (line.length() == 0) continue;
      if (line.charAt(0) == ' ' || line.charAt(0) == '\t') {  // folded header
        if (msg.headerCount > 0) {
          String cont = line;
          cont.trim();
          msg.headers[msg.headerCount - 1].value += " " + cont;
        }
        continue;
      }
      int colon = line.indexOf(':');
      if (colon <= 0) continue;
      String name = line.substring(0, colon);
      name.trim();
      String value = line.substring(colon + 1);
      value.trim();
      msg.addHeader(name, value);
    }
    if (first) return false;

    // Content-Length limits the body (datagrams may carry padding)
    long cl = sipToLong(msg.header("Content-Length"), -1);
    if (cl >= 0 && cl < (long)body.length()) body = body.substring(0, cl);
    msg.body = body;
    return true;
  }

 private:
  static bool parseStartLine(const String& line, SipMessage& msg) {
    if (line.startsWith("SIP/")) {
      msg.isRequest = false;
      int sp1 = line.indexOf(' ');
      if (sp1 < 0) return false;
      int sp2 = line.indexOf(' ', sp1 + 1);
      String codeText = sp2 < 0 ? line.substring(sp1 + 1) : line.substring(sp1 + 1, sp2);
      msg.statusCode = (int)sipToLong(codeText, 0);
      msg.reason = sp2 < 0 ? String() : line.substring(sp2 + 1);
      return msg.statusCode >= 100 && msg.statusCode < 700;
    }
    int sp1 = line.indexOf(' ');
    int sp2 = sp1 < 0 ? -1 : line.indexOf(' ', sp1 + 1);
    if (sp1 <= 0 || sp2 < 0) return false;
    if (line.substring(sp2 + 1) != "SIP/2.0") return false;  // version token
    msg.isRequest = true;
    msg.method = line.substring(0, sp1);
    msg.requestUri = line.substring(sp1 + 1, sp2);
    return msg.requestUri.length() > 0;
  }
};

}  // namespace tinysip
