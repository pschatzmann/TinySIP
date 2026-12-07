#pragma once
// The telephone without a screen: the SIP client, the phones found on the network (PhoneDiscovery),
// the files of the settings, the contacts and the text messages (SD_MMC: the SD card of the ESP32, a directory of the
// computer in the emulator) and the audio: the microphone and the speaker are the AudioStreams the sketch passes. tinysip::TelephoneGUI is the screen and uses this class; a sketch sets up
// the board, the speaker and the WiFi and calls begin() and loop() of both (examples/TelephoneGUI).
// Arduino sketches include this via <TinySIP/gui/GUI.h>.

#include <stddef.h>
#include <math.h>
#include <stdint.h>
#include <SD_MMC.h>
#include <WiFi.h>
#include <WiFiUdp.h>

#include <functional>
#include <memory>
#include <string>

#include <AudioTools.h>
#include "TinySIP/client/SipClient.h"
#include <TinyMDNS.h>

#include "TinySIP/SipConfig.h"
#include "TinySIP/SipLogger.h"
#include "TinySIP/client/SipPhones.h"
#include "TinySIP/SipRtp.h"  // TINYSIP_HAS_AUDIOTOOLS

#if defined(TINYSIP_HAS_AUDIOTOOLS)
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
  std::string number;  ///< the phone number for direct calls (discovery sends it); with a server, the server's
  int ringtone = 0;      ///< the tone of an incoming call: an index of Telephone::ringtoneName()
  int ringVolume = 50;   ///< the volume of the ringtone in percent (0 is silent)
  bool contactsOnly = false;  ///< only callers in the contacts ring (added by hand, or the server's users)
  bool echoCancel = false;    ///< echo cancellation of the microphone (a speaker close to the microphone)

  /// True when the account or the server are the same (else the SIP client has to start again); the ringtone,
  /// contactsOnly and echoCancel do not count.
  bool sameAccount(const PhoneConfig& o) const {
    return user == o.user && password == o.password && server == o.server && number == o.number;
  }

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
  static constexpr const char* MESSAGES_FILE = "/messages.json";  // the text messages (TelephoneGUI)

  /// The telephone's audio: in is the microphone and out the speaker (e.g. AnalogAudioStream objects of
  /// the board). The ringtone and the G.711 calls use 16 bit mono 8 kHz PCM, so both are opened at that
  /// format; a G.722 call switches them to 16 kHz while it lasts (SipClient::onAudioFormat).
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
#if TINYSIP_HAS_AUDIOTOOLS
      client_.setAudio(rtpUdp_, in_, out_);  // the RTP audio of the calls: microphone and speaker
      // a G.722 call has 16 kHz audio: the microphone and the speaker follow the codec of the call
      client_.onAudioFormat([this](uint32_t rate) {
        const audio_tools::AudioInfo info(rate, 1, 16);
        if (in_.audioInfo().sample_rate != rate) in_.setAudioInfo(info);
        if (out_.audioInfo().sample_rate != rate) out_.setAudioInfo(info);
      });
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

  /// The ringtone plays while a call is incoming (the callee's tone, the one chosen by setRingtone())
  /// or ringing (the caller's ringback: always the classic tone). The GUI reports the call state:
  /// ringing(true) starts the pattern again, ringing(false) is silence.
  void ringing(bool on, bool incoming = true) {
    ringing_ = on;
    ringTone_ = incoming ? ringtone_ : 0;
    ringStartMs_ = millis();
    ringSamples_ = 0;
    ringPreviewUntilMs_ = 0;
    ringPhaseLow_ = ringPhaseHigh_ = 0.0f;
  }

  /// The number of ringtones (setRingtone() takes 0 .. ringtoneCount() - 1)
  static int ringtoneCount() { return kRingtoneCount; }
  /// The name of ringtone index ("Classic", "Double", "Beeps"), "" when there is none
  static const char* ringtoneName(int index) {
    return index >= 0 && index < kRingtoneCount ? kRingtones[index].name : "";
  }

  /// Chooses the tone of the incoming calls and its volume in percent (0 is silent, 100 the loudest)
  void setRingtone(int index, int volumePercent) {
    ringtone_ = index >= 0 && index < kRingtoneCount ? index : 0;
    ringVolume_ = volumePercent < 0 ? 0 : volumePercent > 100 ? 100 : volumePercent;
  }

  /// Plays the chosen ringtone for ms (on the settings page), unless a call is ringing
  void previewRingtone(uint32_t ms = 3000) {
    if (ringing_ && ringPreviewUntilMs_ == 0) return;  // a real call rings
    ringing(true, true);
    ringPreviewUntilMs_ = (millis() + ms) | 1;
  }

  int ringtone() const { return ringtone_; }
  int ringVolume() const { return ringVolume_; }

  /// Echo cancellation of the microphone's audio, from the next call on: for a speaker close to the
  /// microphone. False when the library is built without it (see TINYSIP_USE_ECHO_CANCELLATION).
  bool setEchoCancellation(bool on) {
#if TINYSIP_HAS_AUDIOTOOLS
    return client_.media().setEchoCancellation(on);
#else
    return !on;
#endif
  }

#if TINYSIP_HAS_AUDIOTOOLS && TINYSIP_USE_ECHO_CANCELLATION
  /// The echo canceller of the calls, from the next call on, defined in the sketch: SipEchoCanceller
  /// (MDF, with the sketch's FFT) or a SipLMSEchoCanceller (SipLMSEchoCanceller.h). There is no default:
  /// without one, setEchoCancellation(true) does nothing.
  void setEchoCanceller(SipEchoCancellerBase& canceller) { client_.media().setEchoCanceller(canceller); }
#endif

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
  /// True when the storage (the SD card) can be used; it is opened on the first call
  bool hasStorage() {
    openStorage();
    return storageOpen_;
  }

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
      if (!discovery_.begin(discoveryUdp_, cfg.user.c_str(), cfg.number.c_str(), local, TINYSIP_TELEPHONE_LOCAL_PORT)) {
        SIP_LOG_ERROR("Telephone", "cannot start the phone discovery");
      }
    }
    return found;
  }

 public:
  /// Starts looking for the SIP server by mDNS without waiting: the query is sent now (and again on
  /// each call), the answers are read by pollServerSearch(). false when the search cannot start
  /// (no WiFi).
  bool startServerSearch() {
    if (!finder_) {
      // the querier needs our address to join the multicast group: 0.0.0.0 (no WiFi) makes begin() fail
      finder_.reset(new TinyMDNS(mdnsUdp_, WiFi.localIP()));
      if (!finder_->begin("tinysip-finder")) {
        finder_.reset();
        return false;
      }
    }
    return finder_->startQueryService("sip", "udp");
  }

  /// Reads the answers that have arrived for startServerSearch() (does not wait). true and the
  /// address as "ip:port" when the SIP server has answered.
  bool pollServerSearch(String& address) {
    if (!finder_) return false;
    IPAddress server;
    uint16_t port = 0;
    if (!pickServer(*finder_, finder_->pollQueryService(0), server, port)) return false;
    SIP_LOG_INFO("Telephone", "SIP server found by mDNS: " + server.toString() + ":" + String(port));
    address = server.toString() + ":" + String(port);
    return true;
  }

  /// Ends the search of startServerSearch()
  void stopServerSearch() {
    if (!finder_) return;
    finder_->end();
    finder_.reset();
  }

 private:
  /// Finds the SIP server advertised as "tinysip" (SipServer::advertise), searching up to timeoutMs
  /// in 250 ms queries. Returns as soon as the server is found. Blocks: the GUI uses
  /// startServerSearch() and pollServerSearch() instead.
  bool findServer(IPAddress& server, uint16_t& port, uint32_t timeoutMs) {
    TinyMDNS finder(mdnsUdp_, WiFi.localIP());
    if (!finder.begin("tinysip-finder")) return false;
    bool found = false;
    if (timeoutMs < 50) timeoutMs = 50;
    uint32_t until = millis() + timeoutMs;
    while (!found && !sipDue(millis(), until)) {
      uint32_t remain = until - millis();
      const uint32_t queryMs = remain > 250 ? 250 : remain;
      found = pickServer(finder, finder.queryService("sip", "udp", queryMs), server, port);
    }
    if (found) SIP_LOG_INFO("Telephone", "SIP server found by mDNS: " + server.toString() + ":" + String(port));
    finder.end();
    return found;
  }

  /// The TinySIP server among the n answers of a "_sip._udp" query (the highest address when there
  /// are several)
  static bool pickServer(TinyMDNS& finder, int n, IPAddress& server, uint16_t& port) {
    auto prefer = [](const IPAddress& a, const IPAddress& b) {
      for (int k = 0; k < 4; ++k) {
        if (a[k] != b[k]) return a[k] > b[k];
      }
      return false;
    };
    bool found = false;
    for (int i = 0; i < n; i++) {
      const String instance = finder.instanceName(i);
      const String hostName = finder.hostname(i);
      const bool instanceOk = instance.equalsIgnoreCase("tinysip") ||
                              instance.equalsIgnoreCase("tinysip._sip._udp.local") ||
                              instance.equalsIgnoreCase("tinysip._sip._udp.local.");
      if (!(instanceOk || hostName.equalsIgnoreCase("tinysip"))) continue;
      if (static_cast<uint32_t>(finder.IP(i)) == 0) continue;
      SIP_LOG_DEBUG("Telephone", "mDNS SIP candidate: instance='" + instance + "' host='" + hostName + "' ip=" +
                                     finder.IP(i).toString() + ":" + String(finder.port(i)));
      if (!found || prefer(finder.IP(i), server)) {
        server = finder.IP(i);
        port = finder.port(i);
        found = true;
      }
    }
    return found;
  }

  // The ringtones: two tones (high 0: one tone) played in a pattern of on/off times in ms (the
  // first is on), repeated. Written in real time (8000 samples a second), at most a few chunks per loop.
  struct Ringtone {
    const char* name;
    float low;
    float high;
    uint16_t pattern[6];  // on, off, on, off, ...; 0 ends it
  };
  static constexpr int kRingtoneCount = 3;
  static constexpr Ringtone kRingtones[kRingtoneCount] = {
      {"Classic", 440.0f, 480.0f, {2000, 4000, 0, 0, 0, 0}},       // the North American ring
      {"Double", 400.0f, 450.0f, {400, 200, 400, 2000, 0, 0}},     // the British double ring
      {"Beeps", 880.0f, 0.0f, {150, 100, 150, 100, 150, 1350}},  // three short beeps
  };
  static constexpr uint32_t kRingRate = 8000;
  static constexpr uint32_t kRingChunk = 80;  // 10 ms

  // n is the sample count since the call came in: on during the on times of the pattern
  int16_t ringSample(uint32_t n) {
    const Ringtone& tone = kRingtones[ringTone_];
    uint32_t cycle = 0;
    for (uint16_t ms : tone.pattern) cycle += ms;
    uint32_t at = static_cast<uint32_t>((static_cast<uint64_t>(n) * 1000 / kRingRate) % cycle);
    bool on = false;
    for (int i = 0; i < 6 && tone.pattern[i] != 0; i++) {
      if (at < tone.pattern[i]) {
        on = (i % 2) == 0;
        break;
      }
      at -= tone.pattern[i];
    }
    if (!on) return 0;
    // the phases advance only while the tone is on, so each burst is continuous
    const float twoPi = 6.28318530718f;
    ringPhaseLow_ += tone.low / kRingRate;
    if (ringPhaseLow_ >= 1.0f) ringPhaseLow_ -= 1.0f;
    float v = sinf(twoPi * ringPhaseLow_);
    if (tone.high > 0.0f) {
      ringPhaseHigh_ += tone.high / kRingRate;
      if (ringPhaseHigh_ >= 1.0f) ringPhaseHigh_ -= 1.0f;
      v += sinf(twoPi * ringPhaseHigh_);
    } else {
      v *= 2.0f;  // one tone as loud as two
    }
    // 50 % is the level of the earlier fixed ringtone (4000 per tone), 100 % twice that
    const int volume = ringTone_ == ringtone_ ? ringVolume_ : 50;  // the ringback is not changed
    return static_cast<int16_t>(v * 80.0f * static_cast<float>(volume));
  }

  void ringTick(uint32_t nowMs) {
    if (ringPreviewUntilMs_ != 0 && sipDue(nowMs, ringPreviewUntilMs_)) {
      ringing_ = false;  // the preview is over
      ringPreviewUntilMs_ = 0;
    }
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
  std::unique_ptr<TinyMDNS> finder_;  // the server search of startServerSearch()
  WiFiUDP discoveryUdp_;
  WiFiUDP rtpUdp_;  // the RTP packets of the calls
  SipClient client_;
  PhoneDiscovery discovery_;  // the phones on the network, found in the background
  audio_tools::AudioStream& in_;   // the microphone (set by the sketch)
  audio_tools::AudioStream& out_;  // the speaker (set by the sketch)
  bool ringtoneReady_ = false;
  bool audioOpen_ = false;
  bool storageOpen_ = false;
  bool ringing_ = false;
  int ringtone_ = 0;     // the tone of the incoming calls (setRingtone)
  int ringVolume_ = 50;  // in percent
  int ringTone_ = 0;     // the tone playing now (the ringback is 0)
  float ringPhaseLow_ = 0.0f;
  float ringPhaseHigh_ = 0.0f;
  uint32_t ringPreviewUntilMs_ = 0;  // a preview stops by itself
  uint32_t ringStartMs_ = 0;
  uint32_t ringSamples_ = 0;  // samples of the ringtone written since the call came in
  const char* fallbackServer_ = "";
};

}  // namespace tinysip
