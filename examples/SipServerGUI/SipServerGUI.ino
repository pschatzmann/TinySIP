// SIP server (registrar + proxy) with a status screen, drawn with TinyMaterialDesign.
// The same code runs on the ESP32 touch display and on the desktop (SDL window).
// The server is advertised by mDNS as "tinysip", so the telephone GUIs find it.
// The data is kept by the GUI in the storage (here the SD card: SipSDMMCStorage, a directory of the
// computer on the desktop; SipSDStorage, SipSMBStorage and SipFTPStorage are the others), as
// four JSON documents: the settings, the accounts, the registrations and the text messages kept for
// users that are offline (see SipServerGUI::saveChanges()).
// The accounts are read by the server (see examples/SipServer for the documents).

#include <TinySIP.h>
#include <TinySIP/gui/GUI.h>
#include <TinySIP/storage/SipSDMMCStorage.h>
#ifdef IS_DESKTOP
#include <TinySIP/boards/Desktop.h>
#else
#include <TinySIP/boards/HosyondESP32S3_28.h>
#endif

const char* WIFI_SSID = "your-ssid";
const char* WIFI_PASSWORD = "your-password";

// The accounts of the first start (when there is no users file): {"users":[{"name":..,"password":..,"extension":..}, ...]}.
// The list starts empty: a new user registers from its phone with its own password (Self registration
// in the Settings of the server), or add accounts to this list.
const char USERS_JSON[] = "{\"users\":[]}";

// Auto reply (a call from the trunk without an extension): the two RTP ports of the server. The
// recording the caller hears is chosen in Settings ("Choose file": WAV, MP3 or AAC, decoded to
// 8 kHz mono); without one, the caller is only asked for the extension.
const uint16_t AUTO_REPLY_PORT_A = 5080;  // the caller's media
const uint16_t AUTO_REPLY_PORT_B = 5082;  // the callee's media
WiFiUDP autoReplyA;
WiFiUDP autoReplyB;

App<RGB565> app(board, guiTheme<RGB565>());  // the board of the include (boards/)
WiFiUDP udp;
WiFiUDP mdnsUdp;
SipServer server;
SipServerGUI<RGB565> gui(server);
SipSDMMCStorage storage;  // where the data is kept: the SD card

void setup() {
  Serial.begin(115200);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) delay(200);
  String address = WiFi.localIP().toString();  // used in the Via headers

  app.begin();
  if (!server.begin(udp, TINYSIP_DEFAULT_PORT, address)) SIP_LOG_ERROR("SipServerGUI", "cannot open the SIP port");
  if (!server.advertise(mdnsUdp, "tinysip")) SIP_LOG_ERROR("SipServerGUI", "mDNS advertising failed");
  server.setAuthRequired(true);  // the default; the settings file may change it
  board.configure(storage);  // the pins of the board's SD card
  gui.setStorage(storage);
  gui.loadStorage(USERS_JSON, sizeof(USERS_JSON) - 1);

  if (!server.setAutoAttendant(autoReplyA, AUTO_REPLY_PORT_A, autoReplyB, AUTO_REPLY_PORT_B, nullptr, 0)) {
    SIP_LOG_WARN("SipServerGUI", "auto reply not available (arduino-audio-tools)");
  }
  gui.begin(app.screen(), Bounds(0, 0, static_cast<int32_t>(app.width()), static_cast<int32_t>(app.height())));
}

void loop() {
  server.loop();
  gui.setWifiConnected(WiFi.status() == WL_CONNECTED);
  gui.update(millis());  // refreshes the page and saves what changed
  app.update();
}
