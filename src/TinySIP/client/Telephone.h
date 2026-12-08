#pragma once
// Telephone: the telephone without a screen. It keeps the phone working while no screen shows it (e.g. in
// TinyOS, where only the app on the screen exists): the SIP client, the settings and the contacts of the
// phone, the start of the client (the server of the settings, else the one found by mDNS, else direct
// calls), the call state and the ringtone, the presence of the contacts, the text messages, the phones
// found on the network (PhoneDiscovery) and the files (the SipStorage the sketch assigns: the SD card,
// a Windows share or a FTP server). The microphone and the speaker are the AudioStreams the sketch passes.
//
// TelephoneGUI is a view of it: it attaches itself as the listener and can be created and destroyed at
// any time, the telephone goes on.
//
//   tinysip::Telephone telephone(audio, audio);   // SIP client, discovery, files, audio
//   tinysip::SipSDMMCStorage storage;              // where the files are kept (SipStorage.h)
//   tinysip::TelephoneGUI<RGB565> gui(telephone);  // the screen (optional)
//   void setup() {
//     telephone.setStorage(storage);
//     gui.begin(screen, area);                     // begins the telephone too; without a screen:
//   }                                              // telephone.begin()
//   void loop() {
//     telephone.setWifiConnected(WiFi.status() == WL_CONNECTED);  // gui.setWifiConnected() with a screen
//     telephone.loop();
//     gui.update(millis());
//   }
// Arduino sketches include this via <TinySIP/gui/GUI.h>.

#include <stddef.h>
#include <math.h>
#include <stdint.h>
#include <WiFi.h>
#include <WiFiUdp.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <AudioTools.h>
#include <TinyJSON.h>
#include <TinyMDNS.h>

#include "TinySIP/SipConfig.h"
#include "TinySIP/SipDirectory.h"  // PrintJsonSink
#include "TinySIP/SipLogger.h"
#include "TinySIP/SipRtp.h"  // TINYSIP_HAS_AUDIOTOOLS
#include "TinySIP/client/SipClient.h"
#include "TinySIP/client/SipContacts.h"
#include "TinySIP/client/SipMessageHistory.h"
#include "TinySIP/client/SipPhones.h"
#include "TinySIP/storage/SipStorage.h"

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

/// The addresses the phone lists at most (the rows of the Contacts page)
constexpr size_t kTelephoneMaxContacts = 16;

/**
 * @brief State of the phone that the pages show.
 *
 * The state of the phone that the pages show: the WiFi and registration state,
 * whether the server was found, the configuration in use, and the call state.
 */
struct TelephoneState {
  PhoneConfig config;                                // the configuration in use
  std::string number;                                // the number on the dial display
  SipCallState callState = SipCallState::Idle;       // the state of the call
  String peer;                                       // the peer of the call (a SIP URI)
  bool registered = false;                           // registered with the server
  int registrationCode = 0;                          // the code of a failed registration (0: none)
  bool directMode = false;                           // no server: direct calls (setDirectMode)
  uint32_t connectedAtMs = 0;                        // when the call was connected
  bool contactsEditable = false;                     // the phone keeps the contacts (setContactsEditable)
  bool contactsEditing = false;                      // the Edit and Delete icons are shown
  bool clientStarted = false;
  bool serverFound = false;  // the server was found on the network
  bool waitingServer = false;  // waiting for mDNS server while server field is empty
  bool serverSearchDone = false;  // the mDNS search is over (timed out or cancelled): no server
  bool wifi = false;                                 // the Wi-Fi is connected (setWifiConnected)
  std::string nameUsedBy;  // direct calls: the address of another phone with this phone's name (it has the name)
};

/// The name of a peer or dial target, without the display name, the sip: scheme, the host, the port and
/// the parameters: "sip:bob@10.0.0.2", "bob@10.0.0.2:5060" and "\"Bob\" <sip:bob@10.0.0.2>;tag=1" -> "bob".
/// Digits typed on the keypad stay as they are.
inline std::string peerNameOf(const String& peer) {
  String uri = peer;
  uri.trim();
  const int lt = uri.indexOf('<');
  if (lt >= 0) {
    const int gt = uri.indexOf('>', lt);
    uri = gt > lt ? uri.substring(lt + 1, gt) : uri.substring(lt + 1);
  }
  if (uri.startsWith("sip:")) {
    uri = uri.substring(4);
  } else if (uri.startsWith("sips:")) {
    uri = uri.substring(5);
  }
  const int at = uri.indexOf('@');
  if (at >= 0) uri = uri.substring(0, at);
  const int semi = uri.indexOf(';');
  if (semi >= 0) uri = uri.substring(0, semi);
  return std::string(uri.c_str());
}

/// nullptr when name can be a manual contact, else the reason. editing: the name of the row being
/// renamed ("" for a new one). own: this phone's own address.
inline const char* contactProblem(const std::string& name, const std::string& editing, const std::string& own,
                                  const ContactList& contacts) {
  if (name.empty()) return "Enter an address";
  if (!SipClient::isValidUserName(String(name.c_str()))) return "Not a valid user name";
  if (name == own) return "This is your own address";
  if (name == editing) return nullptr;
  if (contacts.has(name, kSourceManual)) return "Already in the list";
  if (!contacts.canAdd(name)) return "The list is full";
  return nullptr;
}

/**
 * @brief What a view of the telephone is told (TelephoneGUI).
 *
 * The telephone calls these when something the screen shows has changed. A view that is attached later
 * reads the state from the telephone (state(), contacts(), the message history) instead.
 */
class TelephoneListener {
 public:
  virtual ~TelephoneListener() = default;
  /// The status line or the dial display changed (registration, call state, name conflict)
  virtual void phoneChanged() {}
  /// The rows of the contact list changed
  virtual void contactsChanged() {}
  /// The contacts became editable or not (the menu of the Contacts page)
  virtual void contactsModeChanged() {}
  /// The configuration in use changed (the own name, the settings fields)
  virtual void configChanged() {}
  /// The search for the server started or ended (the settings page shows "Waiting for SIP server")
  virtual void waitingChanged(bool waiting) { (void)waiting; }
  /// The phone page should be shown (e.g. the client was started)
  virtual void showPhoneRequested() {}
  /// The settings page should be shown (e.g. the configuration is not complete)
  virtual void showSettingsRequested() {}
  /// Cancel on the settings page without a search to end: back to the page before
  virtual void settingsCancelled() {}
  /// The call changed state (after the state and the ringtone were updated)
  virtual void callStateChanged(SipCallState state, const String& peer) {
    (void)state;
    (void)peer;
  }
  /// A text message came in: true when the view kept it (in the history, with its unread mark); else the
  /// telephone keeps it
  virtual bool messageReceived(const std::string& from, const std::string& text) {
    (void)from;
    (void)text;
    return false;
  }
  /// The answer to a message that was sent: true when the view handled it
  virtual bool messageResult(const std::string& target, int code) {
    (void)target;
    (void)code;
    return false;
  }
};

/**
 * @brief The telephone, without a screen.
 *
 * The telephone without a screen: the SIP client, the state of the phone, its contacts and its text
 * messages, the phone discovery, the files of the phone (settings, contacts, messages) and the
 * ringtone. begin() reads the files of the last run, the client starts once the Wi-Fi is connected
 * (setWifiConnected()) and the settings are complete; loop() runs it. One view (TelephoneGUI) can be
 * attached at a time.
 */
class Telephone {
 public:
  /// The text messages kept: per conversation, and conversations
  static constexpr size_t kMaxMessages = 30;
  static constexpr size_t kMaxConversations = 10;

  /// The files of the settings and of the addresses added by hand (in the storage of the board)
  static constexpr const char* CONFIG_FILE = "/config.json";
  static constexpr const char* CONTACTS_FILE = "/contacts.json";
  static constexpr const char* MESSAGES_FILE = "/messages.json";  // the text messages (TelephoneGUI)

  /// Called after each change of the call state (after the attached view): e.g. to show the phone when
  /// a call comes in while no screen shows it
  std::function<void(SipCallState, const String&)> onCallStateChanged;
  /// Called when the phone starts or stops using the audio (ringtone, preview, call): e.g. to stop a music
  /// player that shares the speaker. The format of the phone is set right after onAudioActive(true).
  std::function<void(bool)> onAudioActive;
  /// Called when a text message came in (after the view or the telephone kept it)
  std::function<void(const std::string& from, const std::string& text)> onMessageReceived;

  /// The telephone's audio: in is the microphone and out the speaker (e.g. AnalogAudioStream objects of
  /// the board). The ringtone and the G.711 calls use 16 bit mono 8 kHz PCM, so both are opened at that
  /// format; a G.722 call switches them to 16 kHz while it lasts (SipClient::onAudioFormat).
  Telephone(audio_tools::AudioStream& in, audio_tools::AudioStream& out, const char* fallbackServer = "")
      : contacts_(std::string(), kTelephoneMaxContacts), in_(in), out_(out), fallbackServer_(fallbackServer) {}
  Telephone(const Telephone&) = delete;
  Telephone& operator=(const Telephone&) = delete;

  /// The telephone: the Phone tab and the calls (default on). Off, the calls that come in are refused
  /// (403). Call before begin().
  void setTelephoneActive(bool active) {
    if (begun_) {
      SIP_LOG_WARN("Telephone", "setTelephoneActive() after begin(): ignored");
      return;
    }
    telephoneActive_ = active;
  }
  bool isTelephoneActive() const { return telephoneActive_; }

  /// Text messages (default off). Off, a message that comes in gets 405. Call before begin().
  void setMessagesActive(bool active) {
    if (begun_) {
      SIP_LOG_WARN("Telephone", "setMessagesActive() after begin(): ignored");
      return;
    }
    messagesActive_ = active;
  }
  bool isMessagesActive() const { return messagesActive_; }

  /// Installs the callbacks of the client and reads the settings, the contacts and the messages of the
  /// last run. The client starts when the Wi-Fi is connected (setWifiConnected()) and the settings are
  /// complete. Call once.
  void begin() {
    if (begun_) return;
    if (!telephoneActive_ && !messagesActive_) {
      SIP_LOG_ERROR("Telephone", "neither the telephone nor the messages are active: the telephone is used");
      telephoneActive_ = true;
    }
    begun_ = true;
    client_.onCallState([this](SipCallState callState, const String& peer) { onCallState(callState, peer); });
    client_.onRegistration([this](bool ok, int code) { onRegistration(ok, code); });
    client_.onPresence([this](const String&, bool) { contactsChanged(); });
    client_.onDirectory([this](const std::vector<SipClient::UserEntry>& users) { updateDirectory(users); });
    // the server has no user directory: the phone keeps its own contacts
    client_.onDirectoryUnsupported([this]() { setContactsEditable(true); });
    // "Calls from contacts only": a caller that is not in the contacts gets 403 and does not ring
    client_.setIncomingFilter([this](const String& caller, IPAddress) {
      if (!telephoneActive_) return false;  // no telephone: calls are refused
      return !state_.config.contactsOnly || contacts_.isKnownCaller(std::string(caller.c_str()));
    });
    if (messagesActive_) {
      client_.onMessage([this](const String& from, const String& text) {
        messageReceived(std::string(from.c_str()), std::string(text.c_str()));
      });
      client_.onMessageResult([this](const String& target, int code) {
        messageResult(std::string(target.c_str()), code);
      });
    }
#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
    attachDiscovery(&discovery_);  // the phones on the network are listed as contacts
#endif
    if (storage_ == nullptr) SIP_LOG_WARN("Telephone", "no storage (setStorage()): settings and contacts are not saved");
    // a storage on the network is read once the Wi-Fi is connected (setWifiConnected())
    if (storage_ != nullptr && storage_->needsNetwork()) {
      filesPending_ = true;
    } else {
      loadFiles();
    }
  }

  bool isBegun() const { return begun_; }

  /// The view that is told about the changes (nullptr: none). The view reads the state when it is set.
  void setListener(TelephoneListener* listener) { listener_ = listener; }
  TelephoneListener* listener() const { return listener_; }

  /// The Wi-Fi state. Call from loop(). The SIP client starts when the Wi-Fi is connected and the
  /// settings are complete.
  void setWifiConnected(bool connected) {
    state_.wifi = connected;
    if (connected) SipClock::begin();  // the times of the messages (NTP on the ESP32, once)
    if (connected && filesPending_) {
      filesPending_ = false;
      loadFiles();
      configChanged();
      contactsChanged();
      phoneChanged();
    }
    if (connected && state_.waitingServer) tryStartFromDiscovery();
    if (connected && begun_ && !state_.clientStarted && state_.config.isComplete()) startClient();
  }

  /// Call in loop(): runs the SIP client, the ringtone, the server search, the server's deadline, the
  /// contacts found on the network and the audio of the phone.
  void loop() {
    const uint32_t nowMs = millis();
    client_.loop();
    ringTick(nowMs);
    if (state_.waitingServer && state_.wifi) tryStartFromDiscovery();  // reads the answers, does not wait
    // any answer of the server (a 401 too) shows that it is there: the registration may take a while
    if (serverConnectUntilMs_ != 0 && client_.hasServerAnswered()) serverConnectUntilMs_ = 0;
    if (serverConnectUntilMs_ != 0 && sipDue(nowMs, serverConnectUntilMs_)) startDirectFallback();
    // the discovery task (or any other change) may have changed the list
    if (contacts_.takeChanged()) contactsChanged();
#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
    // another phone on the network has our name: the status line says so
    std::string usedBy;
    PhoneInfo other;
    if (listedDiscovery_ != nullptr && listedDiscovery_->isRunning() && listedDiscovery_->nameConflict(other)) {
      usedBy = other.address.toString().c_str();
    }
    if (usedBy != state_.nameUsedBy) {
      state_.nameUsedBy = usedBy;
      phoneChanged();
    }
#endif
    updateAudio();  // e.g. the preview of a ringtone is over
  }

  // ---- the state

  /// The SIP client.
  SipClient& client() { return client_; }
  TelephoneState& state() { return state_; }
  const TelephoneState& state() const { return state_; }
  ContactList& contacts() { return contacts_; }
  const ContactList& contacts() const { return contacts_; }

  /// The configuration in use (empty until one is applied)
  const PhoneConfig& config() const { return state_.config; }
  /// True while a call rings, is being set up or is connected
  bool isInCall() const { return state_.callState != SipCallState::Idle; }
  /// True while the phone uses the audio (a call, the ringtone or its preview)
  bool isAudioActive() const { return audioActive_; }
  /// True when the SIP client runs (registered with a server, or direct calls): the phone can be called
  bool isReachable() const { return state_.clientStarted; }
  /// True when the calls go directly between the phones (no server).
  bool isDirectMode() const { return state_.directMode; }
  /// True while the phone looks for the SIP server by mDNS
  bool isWaitingForServer() const { return state_.waitingServer; }

  // ---- the settings

  /// Applies a configuration: saves it and starts the client. An incomplete configuration (no user or
  /// no password) asks for the settings page.
  void applyConfig(const PhoneConfig& cfg) {
    setRingtone(cfg.ringtone, cfg.ringVolume);
    setEchoCancellation(cfg.echoCancel);
    if (state_.clientStarted && cfg.isComplete() && cfg.sameAccount(state_.config)) {
      // only the ringtone, the calls or the echo setting changed: the SIP client keeps running
      state_.config = cfg;
      saveSettings();
      showPhone();
      return;
    }
    resetServerWait();
    state_.config = cfg;
    configChanged();
    saveSettings();
    if (!state_.config.isComplete()) {
      showSettings();
      return;
    }
    if (state_.config.server.empty()) {
      showSettings();
      startServerWait();
      return;
    }
    showPhone();
    startClient();
    contactsChanged();
  }

  /// Cancel on the settings page: ends the search for the server (the phones call each other directly),
  /// else the view goes back to the page before
  void cancelSettings() {
    if (state_.waitingServer) {
      finishServerWait();
    } else if (listener_) {
      listener_->settingsCancelled();
    }
  }

  /// A short tone (two beeps, with the volume of the ringtone) when a text message comes in; not during
  /// a call. Default on.
  void setMessageTone(bool on) { messageTone_ = on; }
  /// True when a text message that comes in plays a tone
  bool isMessageTone() const { return messageTone_; }

  /// Plays the tone of a new text message, unless a call is going on or a ringtone plays
  void playMessageTone() {
    if (state_.callState != SipCallState::Idle || ringing_ || ringVolume_ == 0) return;
    setAudioActive(true);
    ringing(true, true);
    ringTone_ = kMessageTone;
    ringPreviewUntilMs_ = (millis() + kMessageToneMs) | 1;  // stops by itself, as a preview
  }

  /// Plays a ringtone (index, volume in percent) for a moment: the choice on the settings page
  void previewRingtone(int index, int volume) {
    if (state_.callState != SipCallState::Idle) return;  // not over a call
    setRingtone(index, volume);
    setAudioActive(true);
    playPreview();
    setRingtone(state_.config.ringtone, state_.config.ringVolume);  // the saved one rings the calls
  }

  /// Finds the SIP server by mDNS. The discovered address is kept for runtime use but does not
  /// overwrite the user's server field.
  bool discoverServer(uint32_t timeoutMs = 5000) {
    String address;
    if (!findServerAddress(address, timeoutMs)) return false;
    state_.serverFound = true;
    discoveredServerAddress_ = std::string(address.c_str());
    return true;
  }

  /// Writes the configuration as {"user":"...","password":"...","server":"...","number":"..."}. The password is
  /// plain text in this document: store it on the device only. Returns false when the output failed.
  bool saveConfig(Print& out) const {
    PrintJsonSink sink(out);
    TinyJSON::Writer w(sink);
    w.beginObject();
    w.write("user", state_.config.user.c_str());
    w.write("password", state_.config.password.c_str());
    w.write("server", state_.config.server.c_str());
    w.write("number", state_.config.number.c_str());
    w.write("ringtone", state_.config.ringtone);
    w.write("ringVolume", state_.config.ringVolume);
    w.write("contactsOnly", state_.config.contactsOnly);
    w.write("echoCancel", state_.config.echoCancel);
    w.endObject();
    return sink.isOk();
  }

  /// Reads a document written by saveConfig() and uses it as the configuration. The client is not
  /// started: it starts when the Wi-Fi is connected and config().isComplete(). Returns false, and keeps
  /// the current configuration, if the document is malformed.
  bool loadConfig(const char* json, size_t length) {
    PhoneConfig cfg;
    bool ok = true;
    auto text = [](const TinyJSON::Value& v, std::string& out) {
      char buf[TINYSIP_JSON_TEXT_MAX];
      if (!v.decode(buf, sizeof(buf)).ok()) return false;
      out = buf;
      return true;
    };
    // a named lambda for each key (TinyJSON keeps a reference to it)
    auto onUser = [&](const TinyJSON::Value& v) {
      if (!text(v, cfg.user)) ok = false;
    };
    auto onPassword = [&](const TinyJSON::Value& v) {
      if (!text(v, cfg.password)) ok = false;
    };
    auto onServer = [&](const TinyJSON::Value& v) {
      if (!text(v, cfg.server)) ok = false;
    };
    auto onNumber = [&](const TinyJSON::Value& v) {  // missing in the files of older versions
      if (!text(v, cfg.number)) ok = false;
    };
    auto onRingtone = [&](const TinyJSON::Value& v) {
      int32_t n = 0;
      if (v.as(n)) cfg.ringtone = static_cast<int>(n);
    };
    auto onRingVolume = [&](const TinyJSON::Value& v) {
      int32_t n = 0;
      if (v.as(n)) cfg.ringVolume = static_cast<int>(n);
    };
    auto onContactsOnly = [&](const TinyJSON::Value& v) {
      bool on = false;
      if (v.as(on)) cfg.contactsOnly = on;
    };
    auto onEchoCancel = [&](const TinyJSON::Value& v) {
      bool on = false;
      if (v.as(on)) cfg.echoCancel = on;
    };
    TinyJSON::Reader reader;
    reader.on("contactsOnly", onContactsOnly);
    reader.on("echoCancel", onEchoCancel);
    reader.on("user", onUser);
    reader.on("password", onPassword);
    reader.on("server", onServer);
    reader.on("number", onNumber);
    reader.on("ringtone", onRingtone);
    reader.on("ringVolume", onRingVolume);
    if (!reader.parse(json, length).ok() || !ok) {
      SIP_LOG_ERROR("Telephone", "settings: malformed JSON");
      return false;
    }
    state_.config = cfg;
    setRingtone(cfg.ringtone, cfg.ringVolume);
    setEchoCancellation(cfg.echoCancel);
    configChanged();
    if (state_.config.isComplete()) showPhone();
    return true;
  }

  // ---- the contacts

  /// The one address list shown on the Contacts page (see SipContacts.h)
  std::vector<PhoneContact> contactList() const { return contacts_.rows(); }

  /// Adds a manual address (the Add dialog and the file); false when it is not valid, own or listed already
  bool addContact(const std::string& name) {
    if (contactProblem(name, "", state_.config.user, contacts_) != nullptr || !contacts_.add(name, kSourceManual)) {
      SIP_LOG_WARN("Telephone", "contact '" + String(name.c_str()) + "' not added");
      return false;
    }
    subscribePresence(name);
    contactsChanged();
    manualChanged();
    return true;
  }

  /// Renames a manual row: the manual source moves to the new name
  bool renameContact(const std::string& oldName, const std::string& name) {
    if (!contacts_.has(oldName, kSourceManual) ||
        contactProblem(name, oldName, state_.config.user, contacts_) != nullptr) {
      return false;
    }
    unsubscribePresence(oldName);
    contacts_.remove(oldName, kSourceManual);
    contacts_.add(name, kSourceManual);
    subscribePresence(name);
    contactsChanged();
    manualChanged();
    return true;
  }

  /// Replaces the manual numbers of a contact (at most kMaxContactNumbers, each with a label). Returns
  /// false if the contact has no manual source or the list is too long.
  bool setContactNumbers(const std::string& name, const std::vector<ContactNumber>& numbers) {
    const bool changed = contacts_.setManualNumbers(name, numbers);
    if (changed) {
      contactsChanged();
      manualChanged();
    }
    return changed;
  }

  /// Takes the manual source from a row; the row stays if the server or discovery still has it
  void deleteContact(const std::string& name) {
    const bool wasManual = contacts_.has(name, kSourceManual);
    unsubscribePresence(name);
    contacts_.remove(name, kSourceManual);
    contactsChanged();
    if (wasManual) manualChanged();
  }

  /// Discover: the server's and the discovered addresses are deleted, the manual ones stay. Then the
  /// server sends its directory again and discovery asks the phones, so both come back in the list.
  void discoverContacts() {
    bool requested = false;
#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
    if (state_.directMode && listedDiscovery_) {
      listedDiscovery_->browseNow();
      requested = true;
    }
#endif
    if (state_.clientStarted && state_.registered && client_.refreshDirectory()) requested = true;
    if (!requested) {
      SIP_LOG_WARN("Telephone", "Discover skipped: no directory/discovery source available");
      return;
    }
    if (contacts_.dropNonManual()) contactsChanged();
  }

  /// Edit mode of the contacts: an Edit icon next to each address and a Delete icon next to each manual one
  void setContactsEditing(bool editing) {
    state_.contactsEditing = editing;
    contactsChanged();
  }

  /// The phone keeps the contacts itself (Add, Edit); turned on when the server has no user directory.
  /// While it is on, the directory of the server is not used.
  void setContactsEditable(bool editable) {
    state_.contactsEditable = editable;
    state_.contactsEditing = false;
    if (listener_) listener_->contactsModeChanged();
    if (!editable && state_.clientStarted && state_.registered) client_.subscribeDirectory();  // the server's list again
    contactsChanged();
  }

  /// True while the contacts are kept in the phone (see setContactsEditable())
  bool isContactEditable() const { return state_.contactsEditable; }

  /// Direct calls: there is no server. The contacts are then the phone's own list (editable) and the
  /// phones found on the network are listed as well. Set to false when a server answers.
  void setDirectMode(bool direct) {
    state_.directMode = direct;
    if (direct) {
      setContactsEditable(true);
    } else if (state_.contactsEditable) {
      setContactsEditable(false);  // the server's list again
    }
#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
    if (!direct && contacts_.forgetDiscovered()) contactsChanged();
#endif
    phoneChanged();
  }

  /// Writes the addresses added by hand as {"contacts":[{"name":"bob","numbers":[{"label":"mobile",
  /// "number":"bob-mobile"}, ...]}, ...]}; "numbers" is left out when the name is dialed. Keep this
  /// document: it is the only copy of these addresses. Returns false when the output failed.
  bool saveContacts(Print& out) const {
    PrintJsonSink sink(out);
    TinyJSON::Writer w(sink);
    w.beginObject();
    w.beginArray("contacts");
    for (const PhoneContact& r : contacts_.rows()) {
      if (!r.has(kSourceManual)) continue;
      w.beginObject();
      w.write("name", r.name.c_str());
      if (!r.manual.empty()) {
        w.beginArray("numbers");
        for (const ContactNumber& n : r.manual) {
          w.beginObject();
          w.write("label", n.label.c_str());
          w.write("number", n.number.c_str());
          w.endObject();
        }
        w.endArray();
      }
      w.endObject();
    }
    w.endArray();
    w.endObject();
    return sink.isOk();
  }

  /// Adds the addresses of a document written by saveContacts() (the older form, names only, too).
  /// Names that are not valid, are this phone's own, or do not fit are skipped and logged. Returns
  /// false if the document is malformed. The rows keep the manual source.
  bool loadContacts(const char* json, size_t length) {
    /**
     * @brief A contact read from the contacts document.
     *
     * A contact read from the contacts document, before it is added to the
     * list.  A malformed entry is dropped without touching the list.
     */
    struct PendingContact {
      std::string name;
      bool hasName = false;
      std::vector<ContactNumber> numbers;
    };
    std::vector<PendingContact> pending;
    PendingContact contact;
    ContactNumber number;
    bool ok = true;
    auto text = [](const TinyJSON::Value& v, std::string& out) {
      char buf[TINYSIP_JSON_TEXT_MAX];
      if (!v.decode(buf, sizeof(buf)).ok()) return false;
      out = buf;
      return true;
    };
    // a named lambda for each path (TinyJSON keeps a reference to it)
    auto onName = [&](const TinyJSON::Value& v) {
      if (contact.hasName || !text(v, contact.name)) {
        ok = false;
        return;
      }
      contact.hasName = true;
    };
    auto onLabel = [&](const TinyJSON::Value& v) {
      if (!text(v, number.label)) ok = false;
    };
    auto onNumber = [&](const TinyJSON::Value& v) {
      if (!text(v, number.number)) ok = false;
    };
    // fires at the start and the end of each element of "numbers"
    auto onNumberEnd = [&](const TinyJSON::Value& v) {
      if (v.type() == TinyJSON::Type::ObjectStart) {
        number = ContactNumber();
      } else if (v.type() == TinyJSON::Type::ObjectEnd) {
        contact.numbers.push_back(number);
        number = ContactNumber();
      }
    };
    // fires at the start and the end of each contact
    auto onContactEnd = [&](const TinyJSON::Value& v) {
      if (v.type() == TinyJSON::Type::ObjectStart) {
        contact = PendingContact();
      } else if (v.type() == TinyJSON::Type::ObjectEnd) {
        pending.push_back(contact);
        contact = PendingContact();
      }
    };
    TinyJSON::Reader reader;
    reader.on("contacts[].name", onName);
    reader.on("contacts[].numbers[].label", onLabel);
    reader.on("contacts[].numbers[].number", onNumber);
    reader.on("contacts[].numbers[]", onNumberEnd);
    reader.on("contacts[]", onContactEnd);
    if (!reader.parse(json, length).ok() || !ok) {
      SIP_LOG_ERROR("Telephone", "contacts: malformed JSON");
      return false;
    }
    for (const PendingContact& c : pending) {
      // the own name has no manual row of its own, but its numbers (the own row exists from the settings)
      const bool own = c.name == state_.config.user;
      if (!c.hasName || !SipClient::isValidUserName(String(c.name.c_str())) ||
          (!own && (!contacts_.canAdd(c.name) || !contacts_.add(c.name, kSourceManual)))) {
        SIP_LOG_WARN("Telephone", "contact '" + String(c.name.c_str()) + "' not loaded");
        continue;
      }
      std::vector<ContactNumber> list;
      for (const ContactNumber& n : c.numbers) {
        if (!n.number.empty() && list.size() < kMaxContactNumbers) list.push_back(n);
      }
      if (!list.empty()) contacts_.setManualNumbers(c.name, list);
    }
    if (state_.clientStarted) subscribeManualPresence();
    contactsChanged();
    return true;
  }

#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
  /// The phones found on the network by a PhoneDiscovery are listed as contacts. Call before the
  /// discovery's begin(), since the task uses the callbacks set here. nullptr stops listing them.
  void attachDiscovery(PhoneDiscovery* discovery) {
    listedDiscovery_ = discovery;
    if (discovery == nullptr) {
      if (contacts_.forgetDiscovered()) contactsChanged();
      return;
    }
    // called from the discovery task; the list locks itself
    discovery->onHeard([this](const PhoneInfo& phone) {
      if (!state_.directMode) return;
      contacts_.discovered(phone, millis());
    });
    discovery->onTime([this, discovery](uint32_t now) {
      if (!state_.directMode) return;
      contacts_.expireDiscovered(now, discovery->expireMs());
    });
    discovery->onStop([this]() { contacts_.forgetDiscovered(); });
  }
#endif

  // ---- the text messages

  /// Where the text messages are kept: the file of the storage, else in RAM
  SipMessageHistory& history() { return *history_; }

  /// The messages sent that have no answer yet: the id in the history and the address. A view that
  /// sends messages adds to it, and the telephone sets the answer when no view is attached.
  std::vector<std::pair<uint32_t, std::string>>& pendingMessages() { return pending_; }

  /// The unread messages of each conversation (by the other side's name), while no view counts them: a
  /// view takes them when it is attached (takeUnread()) and gives its counts back when it goes
  /// (setUnread()). They are marked in the history too, so a file history has them after a restart.
  const std::vector<std::pair<std::string, size_t>>& unreadMessages() const { return unread_; }
  /// All the unread messages (also the ones a view counts while it is attached: see setUnread())
  size_t unreadCount() const {
    size_t n = 0;
    for (const auto& u : unread_) n += u.second;
    return n;
  }
  /// The counts of unread messages, which the view counts from now on
  std::vector<std::pair<std::string, size_t>> takeUnread() {
    std::vector<std::pair<std::string, size_t>> out;
    out.swap(unread_);
    return out;
  }
  /// The unread counts of a view that is detached: the telephone counts on
  void setUnread(std::vector<std::pair<std::string, size_t>> unread) { unread_ = std::move(unread); }

  // ---- the audio, the ringtone and the files

  /// The microphone and the speaker were started by the host (e.g. TinyOS, whose media player uses the
  /// same codec): begin() only sets their format and does not call their begin(). Call before begin().
  void setAudioStarted(bool started) { audioStarted_ = started; }

  /// True while the ringtone (or its preview) plays
  bool isRinging() const { return ringing_; }

  /// Where the files of the telephone are kept (settings, contacts, messages): SipSDMMCStorage,
  /// SipSDStorage, SipSMBStorage, SipFTPStorage... There is no default: without a storage they are kept
  /// in RAM only. Call before begin().
  void setStorage(SipStorage& storage) { storage_ = &storage; }
  SipStorage* storage() { return storage_; }

  /// The folder of the files of the telephone (settings, contacts, messages) in the storage; default the
  /// root ("/config.json", ...). It is created when a file is written. Call before begin().
  void setStorageFolder(const char* folder) {
    folder_ = folder != nullptr ? folder : "";
    while (!folder_.empty() && folder_.back() == '/') folder_.pop_back();
  }

  /// The path of a file of the telephone (CONFIG_FILE, CONTACTS_FILE, MESSAGES_FILE) in its folder
  std::string filePath(const char* name) const { return folder_ + name; }

  /// The number of ringtones (setRingtone() takes 0 .. ringtoneCount() - 1)
  static int ringtoneCount() { return kRingtoneCount; }
  /// The name of ringtone index ("Classic", "Double", "Beeps"), "" when there is none
  static const char* ringtoneName(int index) {
    return index >= 0 && index < kRingtoneCount ? kRingtones[index].name : "";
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

  /// The phone discovery.
  PhoneDiscovery& discovery() { return discovery_; }
  /// True when the storage can be used; it is opened on the first call
  bool hasStorage() {
    openStorage();
    return storageOpen_;
  }

  /// Reads a whole file of the storage into text; false when the file does not exist
  bool readFile(const char* path, std::string& text) {
    if (!hasStorage()) return false;
    return storage_->readFile(path, text);
  }

  /// Writes what save() prints to the file of the storage at path (its folder is made)
  void writeFile(const char* path, const std::function<void(Print&)>& save) {
    if (!hasStorage()) return;
    SIP_LOG_INFO("Telephone", "writing file " + String(path));
    storage_->writeFile(path, save);
  }

 private:
  // ---- events for the view

  void phoneChanged() {
    if (listener_) listener_->phoneChanged();
  }
  void contactsChanged() {
    if (listener_) listener_->contactsChanged();
  }
  void configChanged() {
    contacts_.setOwn(state_.config.user);  // the own name is listed even before the server's directory knows it
    if (listener_) listener_->configChanged();
    contactsChanged();
  }
  void showPhone() {
    if (listener_) listener_->showPhoneRequested();
  }
  void showSettings() {
    if (listener_) listener_->showSettingsRequested();
  }
  void setWaiting(bool waiting) {
    if (listener_) listener_->waitingChanged(waiting);
  }

  // ---- audio

  /// The phone takes the audio (onAudioActive(true), then its format) or gives it back
  void setAudioActive(bool active) {
    if (active == audioActive_) {
      if (active) useAudio();
      return;
    }
    audioActive_ = active;
    if (onAudioActive) onAudioActive(active);
    if (active) useAudio();
  }

  void updateAudio() { setAudioActive(state_.callState != SipCallState::Idle || isRinging()); }

  // ---- calls

  void onCallState(SipCallState callState, const String& peer) {
    if (callState == SipCallState::Connected) {
      state_.connectedAtMs = millis();
      state_.number.clear();  // the digits typed during the call are for a transfer
    }
    // an incoming call goes into the number to dial, so the caller can be called back; it is
    // there again when the call has ended (a connected call uses the number for a transfer)
    if (callState == SipCallState::Incoming) {
      callbackNumber_ = callbackTarget(peer);
      state_.number = callbackNumber_;
    } else if (callState == SipCallState::Idle && !callbackNumber_.empty()) {
      state_.number = callbackNumber_;
      callbackNumber_.clear();
    }
    state_.callState = callState;
    state_.peer = peer;
    // the audio is the phone's before the ringtone starts (a player that shares it stops)
    if (callState != SipCallState::Idle) setAudioActive(true);
    // the ringtone of an incoming call, the ringback while the other phone rings
    ringing(callState == SipCallState::Incoming || callState == SipCallState::Ringing,
                 callState == SipCallState::Incoming);
    if (callState == SipCallState::Idle) updateAudio();
    if (listener_) listener_->callStateChanged(callState, peer);
    phoneChanged();
    if (onCallStateChanged) onCallStateChanged(callState, peer);
  }

  /// What dials the caller of the incoming call: through the server its name (the server routes it),
  /// else its Contact address with the port ("alice@10.0.0.5:5062"). The display shows the name only.
  std::string callbackTarget(const String& peer) const {
    if (!state_.directMode && !client_.isDirectCall()) return peerNameOf(peer);
    String target = client_.peerContact();
    if (target.length() == 0) target = peer;
    if (target.startsWith("sip:")) target = target.substring(4);
    const int semi = target.indexOf(';');  // no URI parameters (;transport=udp)
    if (semi >= 0) target = target.substring(0, semi);
    return std::string(target.c_str());
  }

  void onRegistration(bool ok, int code) {
    if (serverConnectUntilMs_ != 0) {
      serverConnectUntilMs_ = 0;  // the server answered (or the REGISTER timed out): no more deadline
      if (!ok && code == 408) {  // no answer at all: the server cannot be reached
        startDirectFallback();
        return;
      }
    }
    state_.registered = ok;
    state_.registrationCode = code;
    if (ok) {
      // The server pushes the directory after SUBSCRIBE (a server without it: onDirectoryUnsupported)
      client_.subscribeDirectory();
      subscribeManualPresence();  // the addresses added by hand (the ones subscribed already are kept)
    }
    phoneChanged();
  }

  /// Starts the SIP client with the configuration in use, once the Wi-Fi is connected: through a
  /// server (from the settings, else found by mDNS) or with direct calls.
  void startClient() {
    if (!state_.wifi) return;
    PhoneConfig cfg = state_.config;
    if (cfg.server.empty()) {
      if (!discoveredServerAddress_.empty()) {
        cfg.server = discoveredServerAddress_;
      } else if (!state_.serverSearchDone) {
        if (!state_.waitingServer) {
          startServerWait();
          showSettings();
        }
        return;
      }
      // else the search is over without a server: direct calls (or the fallback server)
    }
    // the search for the server is done already: no search again
    const bool server = beginSip(cfg, false);
    setDirectMode(!server);
    // the server must answer the REGISTER in time, else the phones call each other directly
    serverConnectUntilMs_ = server ? (millis() + TINYSIP_SERVER_CONNECT_MS) | 1 : 0;
    clientStarted();
  }

  /// The server of the client does not answer: the client starts again with direct calls, and the
  /// phones on the network are found by the phone discovery
  void startDirectFallback() {
    serverConnectUntilMs_ = 0;
    SIP_LOG_WARN("Telephone", "the SIP server does not answer: direct calls between the phones");
    state_.registered = false;
    state_.registrationCode = 0;
    beginDirect(state_.config);
    setDirectMode(true);
    clientStarted();
  }

  /// The state after the client was started (through a server or direct)
  void clientStarted() {
    state_.clientStarted = true;
    state_.waitingServer = false;
    setWaiting(false);
    contacts_.clearSubscribed();  // a new client has no subscriptions
    // through a server the presence is subscribed once registered (onRegistration): at the start
    // only the REGISTER goes out, a burst of packets is dropped by the ESP32 while it resolves the
    // server's address (and is then sent twice, with the retransmission)
    if (state_.directMode) subscribeManualPresence();
    contactsChanged();
  }

  /// Starts looking for the SIP server by mDNS (the settings have no server address). The search runs
  /// from update() and lasts at most TINYSIP_SERVER_DISCOVERY_MS from when the Wi-Fi is up.
  void startServerWait() {
    state_.waitingServer = true;
    state_.serverFound = false;
    state_.serverSearchDone = false;
    discoveredServerAddress_.clear();
    state_.clientStarted = false;
    nextServerDiscoverAtMs_ = millis();
    serverWaitUntilMs_ = 0;  // set at the first query: the time without Wi-Fi does not count
    setWaiting(true);
  }

  /// Stops the search without starting the client (a new configuration is applied)
  void resetServerWait() {
    serverConnectUntilMs_ = 0;  // the client starts again with the new configuration
    state_.waitingServer = false;
    state_.serverSearchDone = false;
    setWaiting(false);
    nextServerDiscoverAtMs_ = 0;
    serverWaitUntilMs_ = 0;
    discoveredServerAddress_.clear();
    stopServerSearch();
  }

  /// Ends the search without a server (timed out or cancelled): the client starts in direct mode, and
  /// the phones on the network are found by the phone discovery
  void finishServerWait() {
    stopServerSearch();
    state_.waitingServer = false;
    state_.serverSearchDone = true;
    setWaiting(false);
    discoveredServerAddress_.clear();
    SIP_LOG_INFO("Telephone", "no SIP server found: direct calls between the phones");
    showPhone();
    startClient();  // waits for the Wi-Fi when it is not connected (setWifiConnected)
  }

  /// One step of the server search (from update(), does not wait): the mDNS query is sent every
  /// kServerQueryMs, the answers are read as they arrive. The client starts with the server found,
  /// or without a server once TINYSIP_SERVER_DISCOVERY_MS have passed.
  void tryStartFromDiscovery() {
    if (!state_.waitingServer || !state_.wifi) return;
    const uint32_t now = millis();
    if (serverWaitUntilMs_ == 0) serverWaitUntilMs_ = (now + TINYSIP_SERVER_DISCOVERY_MS) | 1;
    if (sipDue(now, nextServerDiscoverAtMs_)) {
      startServerSearch();  // again: a query or its answer may have been lost
      nextServerDiscoverAtMs_ = now + kServerQueryMs;
    }
    String address;
    if (pollServerSearch(address)) {
      stopServerSearch();
      state_.serverFound = true;
      discoveredServerAddress_ = std::string(address.c_str());
      SIP_LOG_INFO("Telephone", "server discovered: starting SIP client");
      state_.waitingServer = false;
      setWaiting(false);
      showPhone();
      startClient();
      return;
    }
    if (sipDue(now, serverWaitUntilMs_)) finishServerWait();
  }

  // ---- contacts

  /// The users of the server go into the one list as the server source. This phone's own number from
  /// the server is what discovery sends.
  void updateDirectory(const std::vector<SipClient::UserEntry>& users) {
#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
    if (state_.directMode) {
      const std::string own(state_.config.user.c_str());
      for (const auto& u : users) {
        if (listedDiscovery_ && std::string(u.name.c_str()) == own) listedDiscovery_->setNumber(u.number);
      }
    }
#endif
    if (contacts_.setDirectory(users)) contactsChanged();
  }

  bool isSubscribed(const std::string& name) const {
    for (const auto& r : contacts_.rows()) {
      if (r.name == name) return r.subscribed;
    }
    return false;
  }

  /// Presence is subscribed for a manual address once (the row remembers it)
  void subscribePresence(const std::string& name) {
    if (!state_.clientStarted || !contacts_.has(name, kSourceManual) || isSubscribed(name)) return;
    client_.subscribe(String(name.c_str()));
    contacts_.setSubscribed(name, true);
  }

  void unsubscribePresence(const std::string& name) {
    if (!state_.clientStarted || !isSubscribed(name)) return;
    client_.unsubscribe(String(name.c_str()));
    contacts_.setSubscribed(name, false);
  }

  void subscribeManualPresence() {
    // subscribePresence() only sets a flag on a row, so the copy stays right
    const std::vector<PhoneContact> rows = contacts_.rows();
    for (const auto& r : rows) {
      if (r.has(kSourceManual)) subscribePresence(r.name);
    }
  }

  void manualChanged() { saveContactsFile(); }

  // ---- messages

  /// A message came in: the view keeps it; without a view it goes into the history and is counted unread
  void messageReceived(const std::string& from, const std::string& text) {
    if (listener_ == nullptr || !listener_->messageReceived(from, text)) {
      SipChatMessage m;
      m.peer = peerNameOf(String(from.c_str()));
      m.address = from;  // the answer goes where it came from
      m.text = text;
      m.unread = true;  // kept in the history: still unread after a restart
      if (history_->add(m) == 0) SIP_LOG_WARN("Telephone", "the message cannot be kept");
      bool counted = false;
      for (auto& u : unread_) {
        if (SipMessageHistory::samePeer(u.first, m.peer)) {
          u.second++;
          counted = true;
        }
      }
      if (!counted) unread_.push_back({m.peer, 1});
    }
    if (messageTone_) playMessageTone();
    if (onMessageReceived) onMessageReceived(from, text);
  }

  /// The answer to a message: the view shows it; without a view the history gets it
  void messageResult(const std::string& target, int code) {
    if (listener_ != nullptr && listener_->messageResult(target, code)) return;
    for (size_t i = 0; i < pending_.size(); i++) {
      if (pending_[i].second != target) continue;
      const uint32_t id = pending_[i].first;
      pending_.erase(pending_.begin() + static_cast<long>(i));
      if (id != 0) history_->setCode(id, code);
      return;
    }
  }

  // ---- files: the settings and the addresses added by hand are kept in the files of the telephone

  /// Reads the settings, the contacts and the text messages of the last run
  void loadFiles() {
    loadSettings();  // the settings and the addresses added by hand of the last run
    loadContactsFile();
    // the text messages are kept in their file (else in RAM, and lost at a restart)
    if (messagesActive_ && hasStorage()) {
      messagesPath_ = filePath(MESSAGES_FILE);
      fileHistory_.reset(
          new SipFileMessageHistory<SipStorage>(*storage_, messagesPath_.c_str(), kMaxMessages, kMaxConversations));
      if (fileHistory_->begin()) {
        history_ = fileHistory_.get();
        unread_ = history_->unreadByPeer();  // the messages not read before the restart
      } else {
        fileHistory_.reset();
      }
    }
    if (state_.config.isComplete() && state_.config.server.empty()) startServerWait();
  }

  void loadSettings() {
    std::string text;
    if (readFile(filePath(CONFIG_FILE).c_str(), text)) loadConfig(text.c_str(), text.size());
  }

  void saveSettings() {
    writeFile(filePath(CONFIG_FILE).c_str(), [this](Print& out) { saveConfig(out); });
  }

  void loadContactsFile() {
    std::string text;
    if (readFile(filePath(CONTACTS_FILE).c_str(), text)) loadContacts(text.c_str(), text.size());
  }

  void saveContactsFile() {
    writeFile(filePath(CONTACTS_FILE).c_str(), [this](Print& out) { saveContacts(out); });
  }

  TelephoneState state_;
  ContactList contacts_;  // the one address list
  TelephoneListener* listener_ = nullptr;
  // the text messages: in the file of the storage, else in RAM
  SipRamMessageHistory ramHistory_{kMaxMessages, kMaxConversations};
  std::unique_ptr<SipFileMessageHistory<SipStorage>> fileHistory_;
  std::string messagesPath_;
  SipMessageHistory* history_ = &ramHistory_;
  std::vector<std::pair<uint32_t, std::string>> pending_;  // the messages sending: id and address
  std::vector<std::pair<std::string, size_t>> unread_;    // the unread messages while no view counts them
  bool telephoneActive_ = true;   // setTelephoneActive()
  bool messagesActive_ = false;   // setMessagesActive()
  bool begun_ = false;
  bool audioActive_ = false;      // the phone uses the audio (onAudioActive)
#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
  PhoneDiscovery* listedDiscovery_ = nullptr;  // attachDiscovery()
#endif
  uint32_t nextServerDiscoverAtMs_ = 0;
  std::string callbackNumber_;  // the caller of the incoming call, dialed by Call afterwards
  uint32_t serverWaitUntilMs_ = 0;  // the end of the server search (0: not started)
  uint32_t serverConnectUntilMs_ = 0;  // the server must answer the REGISTER by then (0: answered or direct)
  static constexpr uint32_t kServerQueryMs = 1000;  // the mDNS query is repeated this often while searching
  std::string discoveredServerAddress_;

  // ---- the SIP client, the server search, the audio and the ringtone

  /// Opens the audio (once) and starts the SIP client with cfg: through the server of cfg, else (with
  /// searchServer) the server found by mDNS, else the fallback server, else direct calls between the
  /// phones. Needs the WiFi. Restarts a client that runs. Returns true when a server is used.
  bool beginSip(const PhoneConfig& cfg, bool searchServer) {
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
      // audio that the host has started already (setAudioStarted()) is not begun again
      const bool micReady = audioStarted_ || in_.begin();
      if (!micReady) SIP_LOG_WARN("Telephone", "no microphone: the calls are silent on this side");
      ringtoneReady_ = audioStarted_ || (shared ? micReady : out_.begin());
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
  /// server of cfg or the fallback server): used when the server cannot be reached. After beginSip().
  void beginDirect(const PhoneConfig& cfg) { startSip(cfg, false, false); }

  /// Sets the format of the ringtone and the G.711 calls (16 bit mono 8 kHz) on the microphone and the
  /// speaker again: when the audio is shared, another user (a music player) may have changed it. A G.722
  /// call switches to 16 kHz by itself.
  void useAudio() {
    if (!audioOpen_) return;
    const audio_tools::AudioInfo info(kRingRate, 1, 16);
    if (in_.audioInfo().sample_rate != kRingRate) in_.setAudioInfo(info);
    if (out_.audioInfo().sample_rate != kRingRate) out_.setAudioInfo(info);
  }

  /// The ringtone plays while a call is incoming (the callee's tone, the one chosen by setRingtone())
  /// or ringing (the caller's ringback: always the classic tone): ringing(true) starts the pattern
  /// again, ringing(false) is silence.
  void ringing(bool on, bool incoming = true) {
    ringing_ = on;
    ringTone_ = incoming ? ringtone_ : 0;
    ringStartMs_ = millis();
    ringSamples_ = 0;
    ringPreviewUntilMs_ = 0;
    ringPhaseLow_ = ringPhaseHigh_ = 0.0f;
  }

  /// Chooses the tone of the incoming calls and its volume in percent (0 is silent, 100 the loudest)
  void setRingtone(int index, int volumePercent) {
    ringtone_ = index >= 0 && index < kRingtoneCount ? index : 0;
    ringVolume_ = volumePercent < 0 ? 0 : volumePercent > 100 ? 100 : volumePercent;
  }

  /// Plays the chosen ringtone for ms (on the settings page), unless a call is ringing
  void playPreview(uint32_t ms = 3000) {
    if (ringing_ && ringPreviewUntilMs_ == 0) return;  // a real call rings
    ringing(true, true);
    ringPreviewUntilMs_ = (millis() + ms) | 1;
  }

  /// Finds the SIP server on the network by mDNS (up to timeoutMs). Returns its address as "ip:port"
  /// in address, or false when none answers. Needs the WiFi.
  bool findServerAddress(String& address, uint32_t timeoutMs) {
    IPAddress server;
    uint16_t port = 0;
    if (!findServer(server, port, timeoutMs)) return false;
    address = server.toString() + ":" + String(port);
    return true;
  }

  /// Opens the storage once (a storage on the network once the Wi-Fi is connected)
  void openStorage() {
    if (storageOpen_ || storage_ == nullptr) return;
    if (storage_->needsNetwork() && !state_.wifi) return;
    storageOpen_ = storage_->begin();
    if (!storageOpen_) SIP_LOG_WARN("Telephone", "storage not available: settings and contacts are not saved");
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

  /// Finds the SIP server advertised as "tinysip" (SipServer::advertise), searching up to timeoutMs
  /// in 250 ms queries. Returns as soon as the server is found. Blocks: the server
  /// search of the settings uses startServerSearch() and pollServerSearch() instead.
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
  static constexpr int kMessageTone = kRingtoneCount;  // after the ringtones: not one to choose
  static constexpr uint32_t kMessageToneMs = 330;         // its two beeps
  static constexpr Ringtone kRingtones[kRingtoneCount + 1] = {
      {"Classic", 440.0f, 480.0f, {2000, 4000, 0, 0, 0, 0}},       // the North American ring
      {"Double", 400.0f, 450.0f, {400, 200, 400, 2000, 0, 0}},     // the British double ring
      {"Beeps", 880.0f, 0.0f, {150, 100, 150, 100, 150, 1350}},  // three short beeps
      {"Message", 1320.0f, 0.0f, {110, 80, 110, 2000, 0, 0}},    // a new text message: two short beeps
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
    // the ringback is not changed; the message tone has the volume of the ringtone
    const int volume = ringTone_ == ringtone_ || ringTone_ == kMessageTone ? ringVolume_ : 50;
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
  bool audioStarted_ = false;  // setAudioStarted(): the host has begun the audio
  SipStorage* storage_ = nullptr;  // setStorage()
  bool storageOpen_ = false;
  bool filesPending_ = false;  // the files of a storage on the network are read when the Wi-Fi is up
  std::string folder_;         // setStorageFolder(): "" is the root
  bool ringing_ = false;
  int ringtone_ = 0;     // the tone of the incoming calls (setRingtone)
  int ringVolume_ = 50;  // in percent
  int ringTone_ = 0;     // the tone playing now (the ringback is 0)
  float ringPhaseLow_ = 0.0f;
  float ringPhaseHigh_ = 0.0f;
  uint32_t ringPreviewUntilMs_ = 0;  // a preview (and the message tone) stops by itself
  bool messageTone_ = true;          // setMessageTone()
  uint32_t ringStartMs_ = 0;
  uint32_t ringSamples_ = 0;  // samples of the ringtone written since the call came in
  const char* fallbackServer_ = "";
};

}  // namespace tinysip
