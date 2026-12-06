// TinySIP client (user agent).
// Connects to WIFI_SSID; the server is the SIP server (the same code runs on the
// boards and on the desktop).
// Serial commands: c = call the target   h = hang up   a = answer   u = unregister
// Incoming calls are answered automatically.
//
// Config: the defaults below. On the desktop (Arduino-Emulator) each value can be set
// by an environment variable, so one executable serves every role:
//   TINYSIP_USER, TINYSIP_PASSWORD, TINYSIP_CALL_TARGET (empty = no automatic call),
//   TINYSIP_LOCAL_PORT, TINYSIP_SIP_SERVER, TINYSIP_SERVER_PORT
//   e.g. TINYSIP_USER=bob TINYSIP_PASSWORD=bob-secret TINYSIP_LOCAL_PORT=5062 ./SipClient
#include <WiFiUdp.h>

#include <TinySIP.h>
#include <WiFi.h>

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

const char* WIFI_SSID = "your-ssid";
const char* WIFI_PASSWORD = "your-password";

WiFiUDP udp;
SipClient client;
bool callPlaced = false;

String user;
String password;
String callTarget;
uint16_t localPort = 5062;
uint16_t serverPort = TINYSIP_DEFAULT_PORT;  // the SIP server (5060 unless it runs elsewhere)
String sipServer = "192.168.1.10";           // the machine running SipServer

void setup() {
  Serial.begin(115200);
  user = configValue("TINYSIP_USER", "alice");
  password = configValue("TINYSIP_PASSWORD", "alice-secret");
  callTarget = configValue("TINYSIP_CALL_TARGET", "");
  localPort = configValue("TINYSIP_LOCAL_PORT", "5062").toInt();
  serverPort = configValue("TINYSIP_SERVER_PORT", String(TINYSIP_DEFAULT_PORT).c_str()).toInt();
  sipServer = configValue("TINYSIP_SIP_SERVER", "192.168.1.10");

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) delay(200);
  IPAddress local = WiFi.localIP();
  IPAddress server;
  server.fromString(sipServer.c_str());

  client.setLocalAddress(local);
  client.onRegistration([](bool ok, int code) {
    Serial.println(ok ? String("registered") : "registration failed: " + String(code));
  });
  client.onCallState([](SipCallState state, const String& peer) {
    Serial.println(String("call ") + sipCallStateName(state) + " " + peer);
    if (state == SipCallState::Incoming) client.answer();
  });
  // the SIP domain is the server's address (the server advertises it as its domain)
  if (!client.begin(udp, localPort, server, serverPort, server.toString(), user.c_str(), password.c_str())) {
    Serial.println("cannot open the SIP port");
  }
}

void loop() {
  client.loop();
  if (callTarget.length() && !callPlaced && client.isRegistered() &&
      client.callState() == SipCallState::Idle) {
    callPlaced = client.call(callTarget.c_str());
  }
  while (Serial.available()) {
    switch (Serial.read()) {
      case 'c': client.call(callTarget.c_str()); break;
      case 'h': client.hangup(); break;
      case 'a': client.answer(); break;
      case 'u': client.unregister(); break;
    }
  }
}
