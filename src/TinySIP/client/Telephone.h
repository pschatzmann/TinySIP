#pragma once
// The telephone without a screen: the SIP client, the phones found on the network (PhoneDiscovery),
// the files of the settings and the contacts (SD_MMC: the SD card of the ESP32, a directory of the
// computer in the emulator) and the audio: the microphone and the speaker are the AudioStreams the sketch passes. tinysip::TelephoneGUI is the screen and uses this class; a sketch sets up
// the board, the speaker and the WiFi and calls begin() and loop() of both (examples/TelephoneGUI).
// Arduino sketches include this via <TinySIP/gui/GUI.h>.

#include <stddef.h>
#include <stdint.h>
#include <SD_MMC.h>
#include <WiFi.h>
#include <WiFiUdp.h>

#include <functional>
#include <string>

#include <AudioTools.h>
#include "TinySIP/client/SipClient.h"
#include <TinyMDNS.h>

#include "TinySIP/SipConfig.h"
#include "TinySIP/SipLogger.h"
#include "TinySIP/client/SipPhones.h"
#include "TinySIP/SipRtp.h"  // TINYSIP_HAS_AUDIOTOOLS

#if defined(TINYSIP_HAS_AUDIOTOOLS)
#include "AudioTools/CoreAudio/AudioEffects/SoundGenerator.h"  // the ringtone: sine generators
#endif

namespace tinysip {

/**
 * @brief The account of the phone, as in settings.
 *
 * The account of the phone, as the settings page edits it: the user, the
 * password, and the server as address or address:port.  An empty server means
 * the server is found by mDNS, and if none answers the phones call each other
 * directly.
 */
struct PhoneConfig {
  std::string user;
  std::string password;
  std::string server;

  /// True when the user and the password are set.
  bool isComplete() const { return !user.empty() && !password.empty(); }
};

/**
 * @brief The telephone logic, without a screen.
 *
 * The telephone logic, without a screen: the SIP client, the phone discovery,
 * the files of the phone on the SD card (settings and contacts), and the
 * ringtone.  begin(cfg) opens the audio and starts the client once the WiFi is
 * up; loop() runs them.
 */
class Telephone {
 public:
  /// The files of the settings and of the addresses added by hand (in the storage of the board)
  static constexpr const char* CONFIG_FILE = "/config.json";
  static constexpr const char* CONTACTS_FILE = "/contacts.json";

  /// The telephone's audio: in is the microphone and out the speaker (e.g. AnalogAudioStream objects of
  /// the board). The calls and the ringtone use 16 bit mono 8 kHz PCM, so both are opened at that format.
  Telephone(audio_tools::AudioStream& in, audio_tools::AudioStream& out, const char* fallbackServer = "")
      : in_(in), out_(out), fallbackServer_(fallbackServer) {}

  /// Starts the telephone with a configuration: the audio is opened (once), and the SIP client is started
  /// with cfg, through the server of the settings, else the server found by mDNS, else the fallback server,
  /// else direct calls between the phones. Needs the WiFi: call it once the WiFi is connected. Calling it
  /// again restarts the SIP client with the new configuration. Returns true when a server is used.
  /// With searchServer false, an empty server in cfg is not looked for by mDNS (the caller has looked
  /// already): the fallback server is used, else direct calls.
  bool begin(const PhoneConfig& cfg, bool searchServer = true) {
    openStorage();
#if defined(ESP32)
    // no WiFi power save: while the radio dozes, the access point holds the packets for the phone,
    // and an INVITE, a 200 OK or a CANCEL arrives seconds late (and the call audio stutters)
    WiFi.setSleep(false);
#endif
    if (!audioOpen_) {
      audioOpen_ = true;
      in_.setAudioInfo(audio_tools::AudioInfo(kRingRate, 1, 16));  // mono, 16 bit, 8 kHz
      out_.setAudioInfo(audio_tools::AudioInfo(kRingRate, 1, 16));
      // one device for both (a codec with a microphone and a speaker, full duplex): it is begun once
      const bool shared = &in_ == &out_;
      const bool micReady = in_.begin();
      if (!micReady) SIP_LOG_WARN("Telephone", "no microphone: the calls are silent on this side");
      ringtoneReady_ = shared ? micReady : out_.begin();
      if (!ringtoneReady_) SIP_LOG_WARN("Telephone", "no audio output: the phone is silent");
#if defined(TINYSIP_HAS_AUDIOTOOLS)
      const audio_tools::AudioInfo info(kRingRate, 1, 16);  // mono, 16 bit, 8 kHz
      ringLow_.begin(info, 440.0f);
      ringHigh_.begin(info, 480.0f);
#endif
#if TINYSIP_HAS_AUDIOTOOLS
      client_.setAudio(rtpUdp_, in_, out_);  // the RTP audio of the calls: microphone and speaker
#endif
      discovery_.setInterval(TINYSIP_DISCOVERY_INTERVAL_MS);  // before the discovery begins
    }
    return startSip(cfg, searchServer, true);
  }

  /// Starts the SIP client with direct calls between the phones, without a server (also not the
  /// server of cfg or the fallback server): used when the server cannot be reached. Call begin() first.
  void beginDirect(const PhoneConfig& cfg) { startSip(cfg, false, false); }

  /// Call in loop(): the SIP client and the ringtone run from here
  void loop() {
    client_.loop();
    ringTick(millis());
  }

  /// The ringtone plays while a call is incoming (the callee's tone) or ringing (the caller's ringback).
  /// The GUI reports the call state: ringing(true) starts the pattern again, ringing(false) is silence.
  void ringing(bool on) {
    ringing_ = on;
    ringStartMs_ = millis();
    ringSamples_ = 0;
  }

  /// Finds the SIP server on the network by mDNS (up to 5 s). Returns its address as "ip:port" in
  /// address, or false when none answers. Needs the WiFi.
  bool discoverServer(String& address, uint32_t timeoutMs = 5000) {
    IPAddress server;
    uint16_t port = 0;
    if (!findServer(server, port, timeoutMs)) return false;
    address = server.toString() + ":" + String(port);
    return true;
  }

  /// The SIP client.
  SipClient& client() { return client_; }
  /// The phone discovery.
  PhoneDiscovery& discovery() { return discovery_; }
  /// Reads a whole file of the storage into text; false when the file does not exist
  bool readFile(const char* path, std::string& text) {
    openStorage();
    if (!SD_MMC.exists(path)) return false;
    File file = SD_MMC.open(path, "r");
    if (!file) return false;
    text.assign(file.size(), '\0');
    text.resize(file.readBytes(&text[0], text.size()));
    file.close();
    return true;
  }

  /// Writes what save() prints to the file of the storage at path
  void writeFile(const char* path, const std::function<void(Print&)>& save) {
    openStorage();
    SIP_LOG_INFO("Telephone", "writing file " + String(path));
    File file = SD_MMC.open(path, "w");
    if (!file) return;
    save(file);
    file.close();
  }

 private:
  /// Opens the SD card once. The settings and contacts are read before the telephone starts.
  void openStorage() {
    if (storageOpen_) return;
    storageOpen_ =   SD_MMC.begin("/sdcard", true);
    if (!storageOpen_) SIP_LOG_WARN("Telephone", "SD card not available: settings and contacts are not saved");
  }

  /// Starts the SIP client with cfg (see begin()). The client is restarted when it runs already.
  bool startSip(const PhoneConfig& cfg, bool searchServer, bool useServer) {
    client_.end();
    discovery_.end();
    IPAddress local = WiFi.localIP();
    IPAddress server;
    uint16_t serverPort = TINYSIP_DEFAULT_PORT;
    // The server of the settings is "address" or "address:port" (the port
    // is the default when there is none).
    String host = cfg.server.c_str();
    const int colon = host.indexOf(':');
    if (colon >= 0) {
      serverPort = static_cast<uint16_t>(host.substring(colon + 1).toInt());
      host = host.substring(0, colon);
    }
    if (serverPort == 0) serverPort = TINYSIP_DEFAULT_PORT;

    // Prefer an explicitly configured server. If none is configured, try
    // mDNS discovery, then the optional fallback server.
    bool found = useServer && host.length() > 0 && server.fromString(host.c_str());
    if (found) {
      SIP_LOG_INFO("Telephone", "SIP server from config: " + server.toString() + ":" + String(serverPort));
    }
    if (!found && searchServer) found = findServer(server, serverPort, 5000);
    if (!found && useServer && fallbackServer_[0] != '\0') found = server.fromString(fallbackServer_);
    if (!host.length() && found) {
      SIP_LOG_INFO("Telephone", "SIP server selected by discovery/fallback: " + server.toString() + ":" +
                                  String(serverPort));
    }

    client_.setLocalAddress(local);
    if (found) {
      // the SIP domain is the server's address: the server advertises it as its domain
      if (!client_.begin(udp_, TINYSIP_TELEPHONE_LOCAL_PORT, server, serverPort, server.toString(),
                         cfg.user.c_str(), cfg.password.c_str())) {
        SIP_LOG_ERROR("Telephone", "cannot start the SIP client: bad user name or SIP port in use");
      }
    } else {
      SIP_LOG_INFO("Telephone", "no SIP server: direct calls between the phones on this network");
      if (!client_.beginDirect(udp_, TINYSIP_TELEPHONE_LOCAL_PORT, local, cfg.user.c_str())) {
        SIP_LOG_ERROR("Telephone", "cannot start the SIP client: bad user name or SIP port in use");
      }
    }
    // Discovery is used only in direct mode. With a SIP server, contacts come
    // from the server directory and we avoid peer discovery announcements.
    if (!found) {
      if (!discovery_.begin(discoveryUdp_, cfg.user.c_str(), "", local, TINYSIP_TELEPHONE_LOCAL_PORT)) {
        SIP_LOG_ERROR("Telephone", "cannot start the phone discovery");
      }
    }
    return found;
  }

  /// Finds the SIP server advertised as "tinysip" (SipServer::advertise), searching up to 5 s in
  /// 1 s queries. Returns as soon as the server is found.
  bool findServer(IPAddress& server, uint16_t& port, uint32_t timeoutMs) {
    // the querier needs our address to join the multicast group: 0.0.0.0 (no WiFi) makes begin() fail
    TinyMDNS finder(mdnsUdp_, WiFi.localIP());
    if (!finder.begin("tinysip-finder")) return false;
    const String wantedShort = "tinysip";
    const String wantedFqdn = "tinysip._sip._udp.local";
    const String wantedFqdnDot = "tinysip._sip._udp.local.";
    bool found = false;
    auto prefer = [](const IPAddress& a, const IPAddress& b) {
      for (int k = 0; k < 4; ++k) {
        if (a[k] != b[k]) return a[k] > b[k];
      }
      return false;
    };
    if (timeoutMs < 50) timeoutMs = 50;
    uint32_t until = millis() + timeoutMs;
    while (!sipDue(millis(), until)) {
      uint32_t remain = until - millis();
      const uint32_t queryMs = remain > 250 ? 250 : remain;
      const int n = finder.queryService("sip", "udp", queryMs);
      for (int i = 0; i < n; i++) {
        const String instance = finder.instanceName(i);
        const String hostName = finder.hostname(i);
        const bool instanceOk = instance.equalsIgnoreCase(wantedShort) || instance.equalsIgnoreCase(wantedFqdn) ||
                                instance.equalsIgnoreCase(wantedFqdnDot);
        const bool hostOk = hostName.equalsIgnoreCase(wantedShort);
        if (!(instanceOk || hostOk)) {
          continue;
        }
        if (static_cast<uint32_t>(finder.IP(i)) == 0) continue;

        SIP_LOG_INFO("Telephone",
                     "mDNS SIP candidate: instance='" + instance + "' host='" + hostName + "' ip=" +
                         finder.IP(i).toString() + ":" + String(finder.port(i)));

        if (!found || prefer(finder.IP(i), server)) {
          server = finder.IP(i);
          port = finder.port(i);
          found = true;
        }
      }
      if (found) break;
    }
    if (found) SIP_LOG_INFO("Telephone", "SIP server found by mDNS: " + server.toString() + ":" + String(port));
    finder.end();
    return found;
  }

  // The ring pattern: 2 s of 440 Hz + 480 Hz, then 4 s of silence, repeated. Written in real time
  // (8000 samples a second), at most a few chunks per loop.
  static constexpr uint32_t kRingRate = 8000;
  static constexpr uint32_t kRingChunk = 80;  // 10 ms

  // n is the sample count since the call came in: the tone is on for the first 2 s of each 6 s
  int16_t ringSample(uint32_t n) {
    const uint32_t cycle = n % (6 * kRingRate);
    if (cycle >= 2 * kRingRate) return 0;
#if defined(TINYSIP_HAS_AUDIOTOOLS)
    // the generators run only while the tone is on, so the tone is continuous within each burst
    return static_cast<int16_t>(ringLow_.readSample() + ringHigh_.readSample());
#else
    const float t = static_cast<float>(n % kRingRate) / kRingRate;  // periodic: no precision loss
    const float twoPi = 6.28318530718f;
    return static_cast<int16_t>(4000.0f * (sinf(twoPi * 440.0f * t) + sinf(twoPi * 480.0f * t)));
#endif
  }

  void ringTick(uint32_t nowMs) {
    if (!ringing_ || !ringtoneReady_) return;
    const uint64_t due = static_cast<uint64_t>(nowMs - ringStartMs_) * kRingRate / 1000;
    int16_t buf[kRingChunk];
    for (int chunk = 0; chunk < 8 && ringSamples_ < due; chunk++) {
      for (uint32_t i = 0; i < kRingChunk; i++) buf[i] = ringSample(ringSamples_ + i);
      out_.write(reinterpret_cast<const uint8_t*>(buf), sizeof(buf));
      ringSamples_ += kRingChunk;
    }
  }

  WiFiUDP udp_;
  WiFiUDP mdnsUdp_;
  WiFiUDP discoveryUdp_;
  WiFiUDP rtpUdp_;  // the RTP packets of the calls
  SipClient client_;
  PhoneDiscovery discovery_;  // the phones on the network, found in the background
  audio_tools::AudioStream& in_;   // the microphone (set by the sketch)
  audio_tools::AudioStream& out_;  // the speaker (set by the sketch)
  bool ringtoneReady_ = false;
  bool audioOpen_ = false;
  bool storageOpen_ = false;
#if defined(TINYSIP_HAS_AUDIOTOOLS)
  audio_tools::SineWaveGenerator<int16_t> ringLow_{4000};   // 440 Hz
  audio_tools::SineWaveGenerator<int16_t> ringHigh_{4000};  // 480 Hz
#endif
  bool ringing_ = false;
  uint32_t ringStartMs_ = 0;
  uint32_t ringSamples_ = 0;  // samples of the ringtone written since the call came in
  const char* fallbackServer_ = "";
};

}  // namespace tinysip
