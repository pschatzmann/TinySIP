// TinySIP server (registrar + proxy).
// Connects to WIFI_SSID and serves SIP on the address it gets (the same code
// runs on the boards and on the desktop).
// Log level: Info by default; SipLogger::logger.setLevel() changes it.
// The data is kept by SipServerFiles in the storage (here the SD card: SipSDMMCStorage, a directory of
// the computer on the desktop; SipSDStorage, SipSMBStorage and SipFTPStorage are the others), in four
// JSON files: the settings, the accounts, the registrations and the text messages kept for users that
// are offline (see SipServerFiles.h).
#include <WiFiUdp.h>

#include <TinyJSON.h>  // the Arduino build finds the library through this include
#include <TinySIP.h>
#include <TinySIP/storage/SipSDMMCStorage.h>

#include <WiFi.h>
const char* WIFI_SSID = "your-ssid";
const char* WIFI_PASSWORD = "your-password";

// The accounts of the first start (when there is no users file): {"users":[{"name":..,"password":..}, ...]}.
// The server keeps only the digest of each password (HA1), and the users file it writes has no passwords.
const char USERS_JSON[] =
    "{\"users\":[{\"name\":\"alice\",\"password\":\"alice-secret\"},"
    "{\"name\":\"bob\",\"password\":\"bob-secret\"}]}";

WiFiUDP udp;
SipServer server;
// where the data is kept: the SD card (pins other than the default ones: storage.setPins(), or
// board.configure(storage) with the board file of the GUI examples, see boards/SipBoard.h)
SipSDMMCStorage storage;
SipServerFiles files(server, storage);  // reads and saves the server's data

void setup() {
  Serial.begin(115200);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) delay(200);
  String address = WiFi.localIP().toString();  // used in the Via headers

  if (!server.begin(udp, TINYSIP_DEFAULT_PORT, address)) {
    Serial.println("cannot open the SIP port");
    return;
  }
  server.setAuthRequired(true);  // the defaults; the settings file may change them
  // the settings, the accounts (those of USERS_JSON at the first start) and the stored messages
  if (!files.begin(USERS_JSON, sizeof(USERS_JSON) - 1)) Serial.println("storage not available: the data is not saved");

  server.onRegistration([](const String& user, bool registered, IPAddress, uint16_t) {
    Serial.println(user + (registered ? " registered" : " unregistered"));
  });
  Serial.println("SIP server at " + address + ":" + String(TINYSIP_DEFAULT_PORT));
}

void loop() {
  server.loop();
  files.saveChanges();  // the settings, accounts and registrations that changed
}
