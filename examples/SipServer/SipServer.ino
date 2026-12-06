// TinySIP server (registrar + proxy).
// Connects to WIFI_SSID and serves SIP on the address it gets (the same code
// runs on the boards and on the desktop).
// Log level: Info by default; SipLogger::logger.setLevel() changes it.
// The data is stored on the SD card (SD_MMC; a directory of the computer on the desktop), in four JSON files:
//   /server-settings.json       the switches: authRequired and selfRegistration (read at start)
//   /server-users.json          the accounts (the digest of each password, not the password), saved when
//                               they change (read at start; a file written with passwords is rewritten)
//   /server-registrations.json  the registrations, saved on each change (for reference: they are
//                               not restored, the clients register again)
//   /server-messages.json       the text messages kept for users that are offline: they are kept
//                               only in this file (SipFileMessageStore), and delivered when the user
//                               registers
#include <SD_MMC.h>
#include <WiFiUdp.h>

#include <TinyJSON.h>  // the Arduino build finds the library through this include
#include <TinySIP.h>

#include <WiFi.h>
const char* WIFI_SSID = "your-ssid";
const char* WIFI_PASSWORD = "your-password";

const char* SETTINGS_FILE = "/server-settings.json";
const char* USERS_FILE = "/server-users.json";
const char* REGISTRATIONS_FILE = "/server-registrations.json";
const char* MESSAGES_FILE = "/server-messages.json";

// The accounts of the first start (when there is no users file): {"users":[{"name":..,"password":..}, ...]}.
// The server keeps only the digest of each password (HA1), and the users file it writes has no passwords.
const char USERS_JSON[] =
    "{\"users\":[{\"name\":\"alice\",\"password\":\"alice-secret\"},"
    "{\"name\":\"bob\",\"password\":\"bob-secret\"}]}";

WiFiUDP udp;
SipServer server;
uint32_t savedUserVersion = 0;  // the accounts as last saved (SipServer::userVersionNumber)
// the text messages for users that are offline, in a JSON file of the SD card
SipFileMessageStore<decltype(SD_MMC)> messages(SD_MMC, MESSAGES_FILE);

// the whole file as text; false when it does not exist
bool readFile(const char* path, String& text) {
  if (!SD_MMC.exists(path)) return false;
  File file = SD_MMC.open(path, "r");
  if (!file) return false;
  text = file.readString();
  file.close();
  return true;
}

void saveSettings() {
  File file = SD_MMC.open(SETTINGS_FILE, "w");
  if (!file) return;
  file.print(String("{\"authRequired\":") + (server.isAuthRequired() ? "true" : "false") +
             ",\"selfRegistration\":" + (server.isSelfRegistration() ? "true" : "false") + "}");
  file.close();
}

// The switches of the settings file. The values of the sketch stay when the file is missing (it is
// written then) or malformed.
void loadSettings() {
  String text;
  if (!readFile(SETTINGS_FILE, text)) {
    saveSettings();
    return;
  }
  bool authRequired = server.isAuthRequired();
  bool selfRegistration = server.isSelfRegistration();
  TinyJSON::Reader reader;
  auto onAuthRequired = [&](const TinyJSON::Value& v) { v.as(authRequired); };
  auto onSelfRegistration = [&](const TinyJSON::Value& v) { v.as(selfRegistration); };
  reader.on("authRequired", onAuthRequired);
  reader.on("selfRegistration", onSelfRegistration);
  if (!reader.parse(text.c_str(), text.length()).ok()) {
    Serial.println("settings file malformed: the defaults of the sketch are used");
    return;
  }
  server.setAuthRequired(authRequired);
  server.setSelfRegistration(selfRegistration);
}

void saveAccounts() {
  File file = SD_MMC.open(USERS_FILE, "w");
  if (!file) return;
  server.saveUsers(file);
  savedUserVersion = server.userVersionNumber();
  file.close();
}

void saveRegistrations() {
  File file = SD_MMC.open(REGISTRATIONS_FILE, "w");
  if (!file) return;
  server.saveBindings(file);
  file.close();
}

void setup() {
  Serial.begin(115200);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) delay(200);
  String address = WiFi.localIP().toString();  // used in the Via headers

  if (!SD_MMC.begin()) Serial.println("SD card not available: the data is not saved");
  // the messages that were waiting for their users when the server stopped are in the file
  if (messages.begin()) server.setMessageStore(messages);
  if (!server.begin(udp, TINYSIP_DEFAULT_PORT, address)) {
    Serial.println("cannot open the SIP port");
    return;
  }
  server.setAuthRequired(true);  // the defaults; the settings file may change them
  loadSettings();

  // the accounts of the users file, or the accounts of the sketch at the first start
  String users;
  if (readFile(USERS_FILE, users)) {
    if (!server.loadUsers(users)) {
      Serial.println("bad users file");
    } else if (users.indexOf("\"password\"") >= 0) {
      saveAccounts();  // a file written by hand: the passwords are replaced by their digests
    }
  } else {
    if (!server.loadUsers(USERS_JSON, sizeof(USERS_JSON) - 1)) Serial.println("bad user document");
    saveAccounts();
  }
  savedUserVersion = server.userVersionNumber();

  server.onRegistration([](const String& user, bool registered, IPAddress, uint16_t) {
    Serial.println(user + (registered ? " registered" : " unregistered"));
    saveRegistrations();
  });
  Serial.println("SIP server at " + address + ":" + String(TINYSIP_DEFAULT_PORT));
}

void loop() {
  server.loop();
  // the accounts are saved when they change (a self-registered account, addUser): not on every
  // registration, which would rewrite the file on the SD card at each refresh
  if (server.userVersionNumber() != savedUserVersion) saveAccounts();
}
