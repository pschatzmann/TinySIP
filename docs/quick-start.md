# Quick start

Server (ESP32 with WiFi, see `examples/SipServer`):

```cpp
#include <WiFi.h>
#include <WiFiUdp.h>
#include <TinySIP.h>

WiFiUDP udp;
SipServer server;

void setup() {
  WiFi.begin("your-ssid", "your-wifi-password");
  while (WiFi.status() != WL_CONNECTED) delay(200);
  server.begin(udp, 5060, WiFi.localIP().toString());  // domain = address
  server.addUser("your-user", "your-password");         // or use self-registration
}

void loop() { server.loop(); }
```

The server numbers each account when it is added (`100`, `101`, ...). Set a number yourself with
`server.setExtension("your-user", "101")`.

Client (see `examples/SipClient`):

```cpp
SipClient client;

void setup() {
  // ... WiFi connected ...
  client.setLocalAddress(WiFi.localIP());
  client.onCallState([](SipCallState s, const String& peer) {
    if (s == SipCallState::Incoming) client.answer();
  });
  IPAddress server;
  server.fromString("192.168.1.10");
  client.begin(udp, 5062, server, 5060, "192.168.1.10", "your-user", "your-password");
}

void loop() {
  client.loop();
  // client.call("other-user");  client.hangup();  client.unregister();
}
```

`loop()` must be called regularly: it reads the socket and runs all SIP timers. Nothing blocks.

See also the [tutorial](tutorial.md), the [user directory](user-directory.md) and the
[desktop build](desktop-build.md).
