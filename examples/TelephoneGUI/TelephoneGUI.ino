// A telephone screen for a TinySIP client, drawn with TinyMaterialDesign.
// The same code runs on the ESP32 touch display and on the desktop (SDL window).
// The tabs at the bottom select the phone, the text messages, the contacts (presence) and the log; the
// settings (user, password and server) are in the menu of the Contacts page. The configuration starts
// empty, so the settings page is shown first. Contacts are added on the Contacts page. Without a server address in the settings, the
// server is found by mDNS ("tinysip"). Without a server (no mDNS answer and no SIP_SERVER) the phones
// call each other directly, and the phones found on the network are listed as contacts.
// Tap the keypad to dial a user name (e.g. "bob"), Call to dial, End to hang up.
// The telephone itself (SIP client, screen, discovery, settings, contacts, ringtone) is Telephone.

// G.722 wideband calls (16 kHz audio) with phones that have it, G.711 with the others. Needs the
// library codec-g722 (libg722); set it to 0 to build without it.
#ifndef TINYSIP_USE_G722
#define TINYSIP_USE_G722 1
#endif
#include <TinySIP.h>
#include <AudioTools/FFT/AudioESP32FFT.h>  // esp32-fft: the FFT of the echo canceller
#include <TinySIP/storage/SipSDMMCStorage.h>  // where the settings, contacts and messages are kept
#include <TinySIP/gui/GUI.h>  // the screen; it uses Telephone (the logic)
#ifdef IS_DESKTOP
#include <TinySIP/boards/Desktop.h>
#else
#include <TinySIP/boards/HosyondESP32S3_28.h>
#endif

const char* WIFI_SSID = "your-ssid";
const char* WIFI_PASSWORD = "your-password";
// used when no server answers the mDNS query; empty = no server (direct calls between the phones)
const char* SIP_SERVER = "";
// what the phone does: calls (the Phone tab) and text messages (the Messages tab); at least one
bool TELEPHONE_ACTIVE = true;
bool MESSAGES_ACTIVE = true;

tinygpu::LCDBoardRotated portraitBoard(board);  // the board of the include (boards/)
App<RGB565> app(portraitBoard, guiTheme<RGB565>());
// the logic: SIP client, discovery, files and the audio of the board (its microphone and speaker)
Telephone telephone(board.microphone(), board.speaker(), SIP_SERVER);
TelephoneGUI<RGB565> gui(telephone);     // the phone screen
// the echo canceller of the calls: MDF with the FFT of esp32-fft (the fastest on an ESP32)
audio_tools::AudioESP32FFT echoFFT;
SipEchoCanceller echoCanceller(echoFFT);
// the files of the phone (settings, contacts, messages): the SD card. Others: SipSDStorage (SD on SPI),
// SipSMBStorage (a Windows share, TinySMB), SipFTPStorage (a FTP server, TinyFTP)
SipSDMMCStorage storage;

void setup() {
  Serial.begin(115200);
  app.begin();
  board.configure(storage);  // the pins of the board's SD card
  telephone.setStorage(storage);
  telephone.setEchoCanceller(echoCanceller);  // used when the Echo cancel setting is on
  gui.setTelephoneActive(TELEPHONE_ACTIVE);
  gui.setMessagesActive(MESSAGES_ACTIVE);
  gui.begin(app.screen(), Bounds(0, 0, static_cast<int32_t>(app.width()), static_cast<int32_t>(app.height())));
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

void loop() {
  telephone.loop();
  gui.setWifiConnected(WiFi.status() == WL_CONNECTED);
  gui.update(millis());
  app.update();
}
