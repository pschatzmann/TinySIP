// The TelephoneGUI sketch with commands on the serial port, for the call tests over the network
// (tests/call_scenarios.py drives it like the desktop phone agent, tests/phone_agent.cpp).
// The screen, the settings and the audio are those of the TelephoneGUI example.
//
// Commands:  login <user> <password> [server]  (no server: found by mDNS, else direct calls)
//            call <target> | answer | reject | hangup | state | ip | log debug|info|warn
//            echo on|off (the echo cancellation from the next call on; not saved) | media
// Events:    READY <ip> | REG ok|fail | STATE <idle|calling|ringing|incoming|connected> <peer> |
//            MODE direct|server | SLOW <part> <ms> | ERR <text> |
//            MEDIA pt=<payload type> sent=<n> received=<n> lost=<n> late=<n> dropped=<n> echo=<0|1>
//                  worst_us=<receive>/<play>/<capture> busy_ms=<time the audio took in the call>
//                  loop_max_ms=<longest loop() in the call>
//                  heap=<free bytes> minheap=<lowest free bytes>
//                  skipped=<microphone samples skipped: the audio was not served in time>
//                  task=<0|1> stack_free=<bytes of the audio task's stack never used, -1 without it>
//                  (the answer to media; worst_us: the longest time of each part of the audio's loop,
//                  in the audio task with TINYSIP_USE_AUDIO_TASK)
//
// WiFi: with WIFI_SSID left as "your-ssid", the board joins the network it joined last (the ESP32 keeps
// it in flash, e.g. from the TelephoneGUI example), so the sketch needs no password.

#include <TinySIP.h>
#include <AudioTools/FFT/AudioESP32FFT.h>  // esp32-fft: the FFT of the echo canceller
#include <TinySIP/storage/SipSDMMCStorage.h>  // where the settings, contacts and messages are kept
#include <TinySIP/gui/GUI.h>
#ifdef IS_DESKTOP
#include <TinySIP/boards/Desktop.h>
#else
#include <TinySIP/boards/HosyondESP32S3_28.h>
#endif

const char* WIFI_SSID = "your-ssid";
const char* WIFI_PASSWORD = "your-password";
const char* SIP_SERVER = "";

tinygpu::LCDBoardRotated portraitBoard(board);
App<RGB565> app(portraitBoard, guiTheme<RGB565>());
Telephone telephone(board.microphone(), board.speaker(), SIP_SERVER);
TelephoneGUI<RGB565> gui(telephone);
// the echo canceller of the calls: MDF with the FFT of esp32-fft (the fastest on an ESP32)
audio_tools::AudioESP32FFT echoFFT;
SipEchoCanceller echoCanceller(echoFFT);
// the files of the phone (settings, contacts, messages): the SD card. Others: SipSDStorage (SD on SPI),
// SipSMBStorage (a Windows share, TinySMB), SipFTPStorage (a FTP server, TinyFTP)
SipSDMMCStorage storage;

String line;
bool lastRegistered = false;
bool lastDirect = false;
bool ready = false;
uint32_t loopMaxMs = 0;  // the longest loop() since the call was connected: the I2S buffers must outlast it

void emit(const String& text) { Serial.println(text); }

void command(const String& text) {
  const int space = text.indexOf(' ');
  const String cmd = space < 0 ? text : text.substring(0, space);
  const String arg = space < 0 ? String() : text.substring(space + 1);
  SipClient& client = telephone.client();
  bool ok = true;
  if (cmd == "login") {
    // login <user> <password> [server]
    PhoneConfig cfg;
    const int s1 = arg.indexOf(' ');
    const int s2 = s1 < 0 ? -1 : arg.indexOf(' ', s1 + 1);
    cfg.user = (s1 < 0 ? arg : arg.substring(0, s1)).c_str();
    cfg.password = (s1 < 0 ? String() : (s2 < 0 ? arg.substring(s1 + 1) : arg.substring(s1 + 1, s2))).c_str();
    cfg.server = (s2 < 0 ? String() : arg.substring(s2 + 1)).c_str();
    gui.applyConfig(cfg);
  } else if (cmd == "call") {
    ok = client.call(arg);
  } else if (cmd == "answer") {
    ok = client.answer();
  } else if (cmd == "reject") {
    ok = client.reject();
  } else if (cmd == "hangup") {
    ok = client.hangup();
  } else if (cmd == "state") {
    emit(String("STATE ") + sipCallStateName(client.callState()) + " " + client.peer());
  } else if (cmd == "log") {
    // log debug|info|warn: the SIP log of the device (debug shows every packet)
    SipLogger::logger.setLevel(arg == "debug" ? SipLogLevel::Debug : arg == "warn" ? SipLogLevel::Warn
                                                                                    : SipLogLevel::Info);
  } else if (cmd == "echo") {
    ok = telephone.setEchoCancellation(arg == "on");
  } else if (cmd == "media") {
    SipMedia& m = client.media();
    emit(String("MEDIA pt=") + String(client.remoteMedia().payloadType) + " sent=" + String(m.packetsSent()) +
         " received=" + String(m.packetsReceived()) + " lost=" + String(m.jitterBuffer().lost()) +
         " late=" + String(m.jitterBuffer().late()) + " dropped=" + String(m.jitterBuffer().dropped()) + " skipped=" + String(m.samplesSkipped()) +
         " echo=" + String(m.isEchoCancelling() ? 1 : 0) + " worst_us=" + String(m.worstTiming().receiveUs) +
         "/" + String(m.worstTiming().playUs) + "/" + String(m.worstTiming().captureUs) +
         " busy_ms=" + String(static_cast<uint32_t>(m.worstTiming().busyUs / 1000)) + " loop_max_ms=" + String(loopMaxMs)
#if defined(ESP32)
         + " heap=" + String(ESP.getFreeHeap()) + " minheap=" + String(ESP.getMinFreeHeap())
#endif
         + " task=" + String(m.isInTask() ? 1 : 0) + " stack_free=" + String(m.taskStackFree()));
  } else if (cmd == "ip") {
    emit("READY " + WiFi.localIP().toString());
  } else if (cmd.length()) {
    emit("ERR unknown command " + cmd);
  }
  if (!ok) emit("ERR " + cmd + " refused");
}

void setup() {
  Serial.begin(115200);
  app.begin();
  board.configure(storage);  // the pins of the board's SD card
  telephone.setStorage(storage);
  telephone.setEchoCanceller(echoCanceller);
  gui.begin(app.screen(), Bounds(0, 0, static_cast<int32_t>(app.width()), static_cast<int32_t>(app.height())));
  // every change of the call state, after the screen has been updated
  gui.onCallStateChanged = [](SipCallState s, const String& peer) {
    if (s == SipCallState::Connected) loopMaxMs = 0;
    emit(String("STATE ") + sipCallStateName(s) + " " + peer);
  };
#if defined(ESP32)
  if (String(WIFI_SSID) == "your-ssid") {
    WiFi.begin();  // the network of the last connection (stored in flash)
  } else {
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
#else
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
#endif
}

// reports a part of the loop that blocks (SLOW <part> <ms>): the SIP packets wait meanwhile
void timed(const char* part, uint32_t startMs) {
  const uint32_t ms = millis() - startMs;
  if (ms >= 150) emit(String("SLOW ") + part + " " + String(ms));
}

void loop() {
  static uint32_t lastLoop = millis();
  const uint32_t loopStart = millis();
  if (loopStart - lastLoop > loopMaxMs) loopMaxMs = loopStart - lastLoop;
  lastLoop = loopStart;
  uint32_t t = millis();
  telephone.loop();
  timed("telephone.loop", t);
  t = millis();
  gui.setWifiConnected(WiFi.status() == WL_CONNECTED);
  gui.update(millis());
  timed("gui.update", t);
  t = millis();
  app.update();
  timed("app.update", t);

  if (!ready && WiFi.status() == WL_CONNECTED) {
    ready = true;
    emit("READY " + WiFi.localIP().toString());
  }
  // the registration and the mode (the call states come from gui.onCallStateChanged)
  SipClient& client = telephone.client();
  if (client.isRegistered() != lastRegistered) {
    lastRegistered = client.isRegistered();
    emit(String("REG ") + (lastRegistered ? "ok" : "fail"));
  }
  if (gui.isDirectMode() != lastDirect) {
    lastDirect = gui.isDirectMode();
    emit(String("MODE ") + (lastDirect ? "direct" : "server"));
  }
  while (Serial.available()) {
    const char c = static_cast<char>(Serial.read());
    if (c == '\n') {
      line.trim();
      command(line);
      line = "";
    } else if (c != '\r') {
      line += c;
    }
  }
}
