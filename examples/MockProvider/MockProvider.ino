// Mock external SIP server: a SIP provider (trunk) for tests of the server's forwarding.
// Any INVITE is challenged with digest authentication (USER and PASSWORD), then answered
// with 180 Ringing and 200 OK. BYE, CANCEL and OPTIONS get 200 OK.
// With an inbound number (e.g. "+4930111101") it also sends one call to the server, 3 s after
// start, as a provider delivers a call to the server's number.
//
// Config: the defaults below. On the desktop (Arduino-Emulator) each value can be set by an
// environment variable, so one executable serves every role:
//   TINYSIP_PORT, TINYSIP_USER, TINYSIP_PASSWORD, TINYSIP_SERVER_IP, TINYSIP_SERVER_PORT,
//   TINYSIP_INBOUND_NUMBER (empty = no inbound call)
//   e.g. TINYSIP_INBOUND_NUMBER=+4930111101 ./MockProvider
#include <WiFi.h>
#include <WiFiUdp.h>

#include <TinySIP.h>

#if defined(TINYSIP_ARDUINO_EMULATOR)
#include <stdlib.h>
#endif

// the value of an environment variable on the desktop, the default otherwise
static String configValue(const char* name, const char* fallback) {
#if defined(TINYSIP_ARDUINO_EMULATOR)
  const char* value = getenv(name);
  if (value) return String(value);
#else
  (void)name;
#endif
  return String(fallback);
}

#define REALM "mock-provider"
#define NONCE "mock-nonce-1"

const char* WIFI_SSID = "your-ssid";
const char* WIFI_PASSWORD = "your-password";

WiFiUDP udp;
SipTransport transport;
String address;  // used in the Contact of the answers

uint16_t port = 5070;
String user = "trunk";
String password = "trunk-secret";
String serverIp = "127.0.0.1";
uint16_t serverPort = 5060;
String inboundNumber;  // empty: no inbound call
bool inboundSent = false;
uint32_t inboundAt = 0;

// the digest response of the INVITE is checked with the account of the mock
bool authorized(const SipMessage& req) {
  String value = req.header("Authorization");
  if (value.length() == 0) value = req.header("Proxy-Authorization");
  SipAuthorization a;
  if (value.length() == 0 || !SipDigest::parseAuthorization(value, a)) return false;
  if (a.username != user || a.nonce != NONCE) return false;
  String expected = SipDigest::computeResponse(a.username, REALM, password.c_str(), "INVITE", a.uri,
                                                        a.nonce, a.qop, a.nc, a.cnonce);
  return a.response == expected;
}

void handle(const SipMessage& msg, IPAddress ip, uint16_t p) {
  if (!msg.isRequest) return;  // answers to our own requests
  if (msg.method == "ACK") return;
  if (msg.method == "INVITE") {
    if (!authorized(msg)) {
      SipMessage challenge = SipMessage::makeResponse(msg, 407);
      challenge.addHeader("Proxy-Authenticate", SipDigest::buildChallenge(REALM, NONCE, false));
      transport.send(ip, p, challenge);
      Serial.println("INVITE " + msg.requestUri + ": challenged");
      return;
    }
    SipMessage ringing = SipMessage::makeResponse(msg, 180);
    ringing.addToTag(sipRandomTag());
    transport.send(ip, p, ringing);

    SipMessage ok = SipMessage::makeResponse(msg, 200);
    ok.addToTag(sipRandomTag());
    ok.addHeader("Contact", "<sip:" + user + "@" + address + ":" + String(port) + ">");
    if (msg.body.length()) {
      ok.addHeader("Content-Type", "application/sdp");
      ok.body = msg.body;
    }
    transport.send(ip, p, ok);
    Serial.println("INVITE " + msg.requestUri + ": answered");
    return;
  }
  // BYE, CANCEL, OPTIONS
  transport.send(ip, p, SipMessage::makeResponse(msg, 200));
}

// a call from the provider to the number of the server
void sendInbound() {
  String uri = "sip:" + inboundNumber + "@" + serverIp;
  SipMessage m = SipMessage::makeRequest("INVITE", uri);
  m.prependHeader("Via", "SIP/2.0/UDP " + address + ":" + String(port) + ";branch=" + sipRandomBranch());
  m.addHeader("From", "<sip:+4912345@" + address + ">;tag=" + sipRandomTag());
  m.addHeader("To", "<" + uri + ">");
  m.addHeader("Call-ID", "inbound-" + sipRandomTag());
  m.addHeader("CSeq", "1 INVITE");
  m.addHeader("Contact", "<sip:" + user + "@" + address + ":" + String(port) + ">");
  m.addHeader("Content-Type", "application/sdp");
  m.body = SipSdp::answer(address, 5084, 0);  // an offer: G.711 PCMU at port 5084
  IPAddress server;
  server.fromString(serverIp.c_str());
  transport.send(server, serverPort, m);
  Serial.println("inbound call to " + uri);
}

void setup() {
  Serial.begin(115200);
  port = configValue("TINYSIP_PORT", "5070").toInt();
  user = configValue("TINYSIP_USER", "trunk");
  password = configValue("TINYSIP_PASSWORD", "trunk-secret");
  serverIp = configValue("TINYSIP_SERVER_IP", "127.0.0.1");
  serverPort = configValue("TINYSIP_SERVER_PORT", "5060").toInt();
  inboundNumber = configValue("TINYSIP_INBOUND_NUMBER", "");

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) delay(200);
  address = WiFi.localIP().toString();
  if (!transport.begin(udp, port)) {
    Serial.println("cannot open the SIP port");
    return;
  }
  Serial.println("mock provider on " + address + ":" + String(port));
  if (inboundNumber.length()) inboundAt = millis() + 3000;
}

void loop() {
  SipMessage msg;
  IPAddress ip;
  uint16_t p = 0;
  while (transport.receive(msg, ip, p)) handle(msg, ip, p);
  if (inboundNumber.length() && !inboundSent && millis() > inboundAt) {
    inboundSent = true;
    sendInbound();
  }
  delay(1);
}
