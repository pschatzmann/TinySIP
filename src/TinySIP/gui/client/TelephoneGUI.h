#pragma once
// TelephoneGUI: the phone screen, drawn with TinyMaterialDesign. The logic (the SipClient, the
// discovery of the phones, the settings and contacts files, the ringtone output) is Telephone,
// which the screen uses.
//
// The screen is the coordinator of its pages, in the way of the TimeServices app: one class per
// page or dialog, each with its own widgets and layout, and a shared context (TelephoneContext.h).
//
//   TelephoneGUI (this file)  the status bar, the tabs, the SIP client's events and the contacts' logic
//    +- PhonePage             the keypad, the dial display and the Call, End and DEL actions
//    +- ContactsPage          the list of the addresses, the menu button and the contact dialogs:
//    |   +- ContactMenu       Add, Edit and Discover
//    |   +- ContactEditDialog the Add and Edit panel (the fields, Delete, OK)
//    |   +- DeleteContactDialog  the delete confirmation
//    |   +- NumberChooserDialog  the numbers of an address to call one of them
//    +- SettingsPage          the user, the password and the server
//    +- LogPage               the last lines of the SIP log
//    +- IncomingCallDialog    Reject and Answer, over any page
//
//   +-----------------------------+
//   | Registered as alice         |  status line (registration, call state, timer)
//   |              bob            |  number being dialed
//   |  [1]  [2]  [3]              |  keypad
//   |  [4]  [5]  [6]              |
//   |  [7]  [8]  [9]              |
//   |  [*]  [0]  [#]              |
//   |  [DEL] [Call] [End]         |  actions (Call becomes Answer, End Reject while ringing)
//   +-----------------------------+
//
//   Tabs (bottom): Phone, Messages, Contacts, Log (the last lines of the SIP log). The settings are not
//   a tab: a tap on the status bar (its menu icon at the right) or Settings in the Contacts menu opens them.
//   Contacts:  all users of the server with a presence icon (filled dot online, ring offline);
//              tap one to put its name in the dial display, then press Call
//              Without a server (setDirectMode) the list is the phone's own (Add, Edit) and the
//              phones found on the network (attachDiscovery) are listed too; tapping one calls it
//   Settings:  User, Password, Server (empty = find it by mDNS), Cancel, Save
//              (the on-screen keyboard edits the fields)
//
// The configuration starts empty. While the user or the password is empty the
// settings page is shown; Save applies the configuration and starts the client.
//
// Contacts show a status icon: a filled dot when online, a ring when offline.
//
// Usage (see examples/TelephoneGUI):
//   App<RGB565> app(board, tinysip::guiTheme<RGB565>());  // board: from boards/ (the dark theme with the TinyFonts fonts)
//   audio_tools::AnalogAudioStream microphone, speaker;
//   tinysip::Telephone telephone(microphone, speaker, SIP_SERVER);  // the logic: SIP client, discovery, files, audio
//   tinysip::TelephoneGUI<RGB565> phone(telephone);   // the screen
//   void setup() {
//     app.begin();
//     phone.begin(app.screen(), Bounds(0, 0, app.width(), app.height()));
//     WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
//   }
//   void loop() {
//     telephone.loop();
//     phone.setWifiConnected(WiFi.status() == WL_CONNECTED);
//     phone.update(millis());
//     app.update();
//   }
//
// The GUI installs the call state and registration callbacks of the client.
// Requires TinyMaterialDesign (and TinyGPU).

#include <stddef.h>
#include <stdint.h>
#include <SPI.h>   // display (TinyGPU)
#include <Wire.h>  // touch (TinyGPU)
#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoardRotated.h>  // the board of a sketch: a landscape panel is rotated to portrait
#include <TinyMaterialDesign.h>
#include "TinySIP/gui/client/SipTheme.h"  // guiTheme(): the theme of the screens
#include <stdio.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "TinySIP/SipDirectory.h"
#include "TinySIP/client/Telephone.h"  // the logic: SIP client, discovery, files and ringtone output
#include "TinySIP/client/SipClient.h"
#include "TinySIP/SipDialog.h"
#include "TinySIP/SipLogBuffer.h"
#include "TinySIP/SipLogger.h"
#include "TinySIP/client/SipPhones.h"
#include "TinySIP/client/SipContacts.h"
#include "TinySIP/gui/client/TelephoneContext.h"
#include "TinySIP/gui/client/TelephoneWidgets.h"
#include "TinySIP/gui/client/PhonePage.h"
#include "TinySIP/gui/client/ContactsPage.h"
#include "TinySIP/gui/client/SettingsPage.h"
#include "TinySIP/gui/client/LogPage.h"
#include "TinySIP/gui/client/MessagesPage.h"
#include "TinySIP/gui/client/IncomingCallDialog.h"

namespace tinysip {

/**
 * @brief The telephone screen.
 *
 * The telephone screen: the coordinator of the pages, the dialogs, the status
 * bar and the tabs of the phone.  It keeps the contacts and the settings in
 * step with the Telephone logic, and it is the public API of the screen:
 * begin(), update(), setWifiConnected(), and the files of the contacts and the
 * settings.
 */
template <typename RGB_T = TINYMD_DEFAULT_RGB_T>
class TelephoneGUI {
 public:
  /// Called after each change of the call state, once the screen has been updated (the GUI keeps the
  /// client's own callback): e.g. for a log or a test driver
  std::function<void(SipCallState, const String&)> onCallStateChanged;

  /// The screen of the telephone. The logic (SIP client, discovery, files, ringtone) is the app's.
  explicit TelephoneGUI(Telephone& app)
      : app_(app),
        client_(app.client()),
        contacts_(std::string(), kTelephoneMaxContacts),
        ctx_(app, client_, contacts_, state_),
        addressItem_(""),
        phone_(ctx_),
        contactsPage_(ctx_),
        settings_(ctx_),
        log_(ctx_),
        messages_(ctx_),
        incoming_(ctx_) {
    ctx_.showPage = [this](int index) { showPage(index); };
    ctx_.dial = [this](const std::string& number) { dial(number); };
    ctx_.updateTabs = [this]() { updateTabs(); };
    ctx_.showSettings = [this]() { showSettings(); };
    ctx_.discover = [this]() { discoverContacts(); };
    ctx_.applyConfig = [this](const PhoneConfig& cfg) { applyConfig(cfg); };
    ctx_.previewRingtone = [this](int index, int volume) {
      if (state_.callState != SipCallState::Idle) return;  // not over a call
      app_.setRingtone(index, volume);
      app_.previewRingtone();
      app_.setRingtone(state_.config.ringtone, state_.config.ringVolume);  // the saved one rings the calls
    };
    ctx_.cancelSettings = [this]() {
      if (state_.waitingServer) {
        finishServerWait();  // Cancel ends the search: the phones call each other directly
      } else {
        showPage(settingsFrom_);  // back to the page the settings were opened from
      }
    };
    ctx_.addContact = [this](const std::string& name) { return addContactName(name); };
    ctx_.renameContact = [this](const std::string& oldName, const std::string& name) {
      return renameContact(oldName, name);
    };
    ctx_.setContactNumbers = [this](const std::string& name, const std::vector<ContactNumber>& numbers) {
      return setContactNumbers(name, numbers);
    };
    ctx_.deleteContact = [this](const std::string& name) { deleteContact(name); };
  }

  /// Shows the Wi-Fi state in the status bar. Call from loop(). The SIP client starts when the Wi-Fi
  /// is connected and the settings are complete.
  void setWifiConnected(bool connected) {
    statusBar_.wifi().setConnected(connected);
    const bool came = connected && !state_.wifi;  // the WiFi came up just now
    state_.wifi = connected;
    (void)came;
    if (connected && state_.waitingServer) tryStartFromDiscovery();
    if (connected && !state_.clientStarted && state_.config.isComplete()) startClient();
  }

  /// Finds the SIP server by mDNS. The discovered address is kept for runtime
  /// use but does not overwrite the user's server field.
  bool discoverServer(uint32_t timeoutMs = 5000) {
    String address;
    if (!app_.discoverServer(address, timeoutMs)) return false;
    state_.serverFound = true;
    discoveredServerAddress_ = std::string(address.c_str());
    return true;
  }

  /// The telephone: the Phone tab and the calls (default on). Off, the phone has no Phone tab and
  /// refuses the calls that come in (403); a tap on a contact writes a message instead. Call before begin().
  void setTelephoneActive(bool active) {
    if (begun_) {
      SIP_LOG_WARN("TelephoneGUI", "setTelephoneActive() after begin(): ignored");
      return;
    }
    telephoneActive_ = active;
  }
  /// True when the telephone (calls) is active.
  bool isTelephoneActive() const { return telephoneActive_; }

  /// Text messages: the Messages tab (default off). Off, a message that comes in gets 405. Call before
  /// begin(). See docs/text-messages.md.
  void setMessagesActive(bool active) {
    if (begun_) {
      SIP_LOG_WARN("TelephoneGUI", "setMessagesActive() after begin(): ignored");
      return;
    }
    messagesActive_ = active;
  }
  /// True when text messages are active.
  bool isMessagesActive() const { return messagesActive_; }

  /// The page ids of showPage() / openPage()
  static constexpr int kPagePhone = 0;
  static constexpr int kPageContacts = 1;
  static constexpr int kPageSettings = 2;
  static constexpr int kPageLog = 3;
  static constexpr int kPageMessages = 4;

  /// Lays the pages out in area and adds them to the screen. Call once in setup().
  /// The settings page is shown when the configuration is not complete.
  void begin(tinymd::Screen<RGB_T>& screen, tinymd::Bounds area) {
    ctx_.screen = &screen;
    const int32_t x = area.x;
    const int32_t w = area.w;
    const int32_t tabH = 48;  // the tab bar at the bottom
    const int32_t barH = tinymd::StatusBar<RGB_T>::kDefaultHeight;
    const int32_t y = area.y + barH;  // the pages start below the status bar
    const int32_t h = area.h - tabH - barH;
    const tinymd::Bounds pages(x, y, w, h);

    // ---- status bar (top, fixed): the phone's address on the left, Wi-Fi on the right
    statusBar_.bounds = tinymd::Bounds(x, area.y, w, barH);
    statusBar_.clock().setVisible(false);
    statusBar_.bluetooth().setVisible(false);
    statusBar_.battery().setVisible(false);
    statusBar_.wifi().setStrength(4);
    statusBar_.addLeft(addressItem_);
    statusBar_.addRight(menuItem_);  // a tap on the bar opens the settings, from any page
    statusBar_.onClick = [this]() {
      if (!settings_.view.visible) showSettings();
    };
    screen.addFixedWidget(statusBar_);

    if (!telephoneActive_ && !messagesActive_) {
      SIP_LOG_ERROR("TelephoneGUI", "neither the telephone nor the messages are active: the telephone is used");
      telephoneActive_ = true;
    }
    begun_ = true;
    // ---- the pages and the dialogs (each lays itself out in pages)
    phone_.begin(pages);
    messages_.begin(pages);
    contactsPage_.begin(pages);
    settings_.begin(pages);
    log_.begin(pages);
    incoming_.begin(pages);
    screen.addWidget(phone_.view);
    screen.addWidget(messages_.view);
    screen.addWidget(contactsPage_.view);
    screen.addWidget(settings_.view);
    screen.addWidget(log_.view);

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

    // text messages: listed on the Messages page; without it the client answers 405
    if (messagesActive_) {
      client_.onMessage([this](const String& from, const String& text) {
        messages_.received(std::string(from.c_str()), std::string(text.c_str()));
        updateTabs();  // the unread mark
      });
      client_.onMessageResult([this](const String& target, int code) {
        messages_.result(std::string(target.c_str()), code);
      });
    }

    // ---- tab bar: selects the page. Phone and Messages only when they are active; Settings is opened
    // from the Contacts menu, which leaves room for both
    tabs_ = tinymd::TabBar<RGB_T>(tinymd::Bounds(x, y + h, w, tabH));
    tabPages_.clear();
    if (telephoneActive_) tabPages_.push_back(kPagePhone);
    if (messagesActive_) tabPages_.push_back(kPageMessages);
    tabPages_.push_back(kPageContacts);
    tabPages_.push_back(kPageLog);
    updateTabs();
    tabs_.onChange = [this](int index) {
      const int page = index >= 0 && index < static_cast<int>(tabPages_.size()) ? tabPages_[index] : kPagePhone;
      if (page == kPagePhone) {
        showPhone();
      } else if (page == kPageContacts) {
        showContacts();
      } else {
        showPage(page);  // Settings keeps what was typed, Log and Messages are read again
      }
    };
    screen.addWidget(tabs_);
#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
    attachDiscovery(&app_.discovery());  // the phones on the network are listed as contacts
#endif
    loadSettings();  // the settings and the addresses added by hand of the last run
    loadContactsFile();
    // the text messages are kept in their file (else in RAM, and lost at a restart)
    if (messagesActive_ && app_.hasStorage() && messageFile_.begin()) messages_.setHistory(messageFile_);
    showConfigInUse();  // the fields are created above, so they are filled here
    refresh();
    if (state_.config.isComplete() && state_.config.server.empty()) {
      showSettings();
      startServerWait();
    } else if (state_.config.isComplete()) {
      showPhone();
    } else {
      showSettings();
    }
  }

  /// Applies a configuration: shows the phone and starts the client. An incomplete
  /// configuration (no user or no password) keeps the settings page open.
  void applyConfig(const PhoneConfig& cfg) {
    app_.setRingtone(cfg.ringtone, cfg.ringVolume);
    app_.setEchoCancellation(cfg.echoCancel);
    if (state_.clientStarted && cfg.isComplete() && cfg.sameAccount(state_.config)) {
      // only the ringtone, the calls or the echo setting changed: the SIP client keeps running
      state_.config = cfg;
      saveSettings();
      showPhone();
      return;
    }
    resetServerWait();
    state_.config = cfg;
    showConfigInUse();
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

  /// Shows the SIP log page (the last lines of the log)
  void showLog() { showPage(3); }

  /// Shows the settings page with the configuration in use
  void showSettingsPage() { showSettings(); }

  /// Edit mode of the contacts: an Edit icon next to each address (the numbers of a server row, the name
  /// and numbers of a manual one) and a Delete icon next to each manual address. Works in every mode.
  void setContactsEditing(bool editing) {
    state_.contactsEditing = editing;
    contactsChanged();
  }

  /// Replaces the manual numbers of a contact (at most kMaxContactNumbers, each with a label). The
  /// server's extension and the number found by discovery are not changed. Returns false if the
  /// contact has no manual source or the list is too long.
  bool setContactNumbers(const std::string& name, const std::vector<ContactNumber>& numbers) {
    const bool changed = contacts_.setManualNumbers(name, numbers);
    if (changed) {
      contactsChanged();
      manualChanged();
    }
    return changed;
  }

  /// Opens the list to pick the number of a contact to call (also used by the screenshot driver)
  void showNumberChooser(const char* name) { contactsPage_.showNumbers(name); }

  /// A tap on the row of a contact (as the Contacts page does): dials it, or lists its numbers
  void tapContact(size_t index) { contactsPage_.tap(index); }

  /// Shows the incoming-call popup for peer, as an incoming call does (also used by the screenshot driver)
  void showIncomingCall(const char* peer) { onCallState(SipCallState::Incoming, String(peer)); }

  /// Shows a page: kPagePhone, kPageContacts, kPageSettings, kPageLog or kPageMessages (also used by the
  /// screenshot driver)
  void openPage(int index) { showPage(index); }

  /// The messages page (also used by the screenshot driver and the tests)
  MessagesPage<RGB_T>& messagesPage() { return messages_; }

  /// Opens the menu of the contacts page, as its button does (also used by the screenshot driver)
  void showContactMenu() { contactsPage_.showMenu(); }

  /// Opens the Add dialog (also used by the screenshot driver)
  void showAddContact() { contactsPage_.showAdd(); }

  /// Opens the delete confirmation of a contact (also used by the screenshot driver)
  void showDeleteContact(size_t index) { contactsPage_.showDelete(index); }

  /// Opens the Edit dialog of a row of the list (as the Edit icon does)
  void showEditContact(size_t row) { contactsPage_.showEdit(row); }

  /// Shows the contacts page with the current presence
  void showContacts() {
    showPage(1);
    contactsChanged();
  }

  /// Lets the user keep the contacts in the phone: the Contacts page then has a menu with Add and
  /// Edit (Edit shows an Edit and a Delete icon next to each address). The phone turns it on by
  /// itself when the server has no user directory; the application may call it too. While it is
  /// on, the phone's own list is shown and the directory of the server is not used.
  void setContactsEditable(bool editable) {
    state_.contactsEditable = editable;
    state_.contactsEditing = false;
    contactsPage_.layoutMenu();
    if (!editable && state_.clientStarted && state_.registered) client_.subscribeDirectory();  // the server's list again
    contactsChanged();
  }

  /// True while the contacts are kept in the phone (see setContactsEditable())
  bool isContactEditable() const { return state_.contactsEditable; }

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
      SIP_LOG_ERROR("TelephoneGUI", "contacts: malformed JSON");
      return false;
    }
    for (const PendingContact& c : pending) {
      // the own name has no manual row of its own, but its numbers (the own row exists from the settings)
      const bool own = c.name == state_.config.user;
      if (!c.hasName || !SipClient::isValidUserName(String(c.name.c_str())) ||
          (!own && (!contacts_.canAdd(c.name) || !contacts_.add(c.name, kSourceManual)))) {
        SIP_LOG_WARN("TelephoneGUI", "contact '" + String(c.name.c_str()) + "' not loaded");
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

  /// Loads the contacts from a JSON document held in a String.
  bool loadContacts(const String& json) { return loadContacts(json.c_str(), json.length()); }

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

  /// Reads a document written by saveConfig() and shows it as the configuration in use. The client
  /// is not started: it starts when the Wi-Fi is connected and config().isComplete().
  /// Returns false, and keeps the current configuration, if the document is malformed.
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
      SIP_LOG_ERROR("TelephoneGUI", "settings: malformed JSON");
      return false;
    }
    state_.config = cfg;
    app_.setRingtone(cfg.ringtone, cfg.ringVolume);
    app_.setEchoCancellation(cfg.echoCancel);
    showConfigInUse();
    if (state_.config.isComplete()) showPhone();
    return true;
  }

  /// Loads the settings from a JSON document held in a String.
  bool loadConfig(const String& json) { return loadConfig(json.c_str(), json.length()); }

  /// The one address list shown on the Contacts page (see SipContacts.h)
  std::vector<PhoneContact> contactList() const { return contacts_.rows(); }

  /// Adds an address to the contacts of the phone, in every mode. Returns false if the address is
  /// empty, not a valid user name, this phone's own, or already listed.
  bool addContact(const String& address) { return addContactName(std::string(address.c_str())); }

  /// The configuration in use (empty until one is applied)
  const PhoneConfig& config() const { return state_.config; }

  /// Direct calls: there is no server. The contacts are then the phone's own list (editable) and
  /// the phones found on the network are listed as well. Set to false when a server answers.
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
    refresh();
  }

  /// True when the calls go directly between the phones (no server).
  bool isDirectMode() const { return state_.directMode; }
  /// True while the phone looks for the SIP server by mDNS (the settings page shows "Waiting for SIP server")
  bool isWaitingForServer() const { return state_.waitingServer; }

#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
  /// The phones found on the network by a PhoneDiscovery are listed as contacts, and tapping one dials
  /// it at its address. Call before the discovery's begin(), since the task uses the callbacks set here.
  /// nullptr stops listing them.
  void attachDiscovery(PhoneDiscovery* discovery) {
    discovery_ = discovery;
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

  /// Keeps the call timer running. Call from loop() with millis().
  void update(uint32_t nowMs) {
    log_.tick(nowMs);
    settings_.tick(nowMs);
    if (messagesActive_) messages_.tick(nowMs);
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
    if (discovery_ != nullptr && discovery_->isRunning() && discovery_->nameConflict(other)) {
      usedBy = other.address.toString().c_str();
    }
    if (usedBy != state_.nameUsedBy) {
      state_.nameUsedBy = usedBy;
      refresh();
    }
#endif
    if (state_.callState == SipCallState::Connected && nowMs - lastTickMs_ >= 1000) {
      lastTickMs_ = nowMs;
      refresh();
    }
  }

  /// The number typed so far
  const std::string& number() const { return state_.number; }

  /// Replaces the number shown (e.g. from a contact list)
  void setNumber(const char* text) {
    state_.number = text ? text : "";
    refresh();
  }

 private:
  // ---- pages

  /// Shows one page (kPagePhone, kPageContacts, kPageSettings, kPageLog, kPageMessages) and selects its
  /// tab (none for Settings)
  void showPage(int index) {
    if (index == kPagePhone && !telephoneActive_) index = kPageMessages;
    if (index == kPageMessages && !messagesActive_) index = kPagePhone;
    if (index != kPageSettings) settingsFrom_ = index;
    phone_.view.visible = index == kPagePhone;
    contactsPage_.view.visible = index == kPageContacts;
    settings_.view.visible = index == kPageSettings;
    log_.view.visible = index == kPageLog;
    messages_.view.visible = index == kPageMessages;
    if (index == kPageLog) log_.refresh();
    if (index == kPageMessages) messages_.shown();
    settings_.hideKeyboard();
    if (index != kPageMessages) messages_.hideKeyboard();
    tabs_.setSelectedIndex(-1);  // Settings is not a tab
    for (size_t t = 0; t < tabPages_.size(); t++) {
      if (tabPages_[t] == index) tabs_.setSelectedIndex(static_cast<int>(t));
    }
    updateTabs();
    invalidate();
  }

  /// The tab labels: Messages is marked while messages are unread
  void updateTabs() {
    const bool mark = messages_.unread() > 0;
    if (!tabPages_.empty() && mark == tabsMarked_ && tabsBuilt_) return;
    const int selected = tabs_.selectedIndex();
    tabs_.clearTabs();
    for (int page : tabPages_) {
      switch (page) {
        case kPagePhone: tabs_.addTab("Phone"); break;
        case kPageMessages: tabs_.addTab(mark ? "Messages*" : "Messages"); break;
        case kPageContacts: tabs_.addTab("Contacts"); break;
        default: tabs_.addTab("Log"); break;
      }
    }
    tabs_.setSelectedIndex(selected);
    tabsMarked_ = mark;
    tabsBuilt_ = true;
    invalidate();
  }

  void showPhone() { showPage(0); }

  void showSettings() { settings_.show(); }

  /// The own name (the contacts and the status bar) and the settings fields show the configuration in use
  void showConfigInUse() {
    contacts_.setOwn(state_.config.user);
    addressItem_.setText(state_.config.user.c_str());  // the SIP user name, at the left of the status bar
    settings_.fill();
    contactsChanged();  // the own name is listed even before the server's directory knows it
  }

  /// A dial display change: the number goes to the display and the phone page is shown. Without the
  /// telephone, the number becomes the address of a message.
  void dial(const std::string& number) {
    if (!telephoneActive_) {
      showPage(kPageMessages);
      messages_.writeTo(number);
      return;
    }
    state_.number = number;
    showPhone();
    refresh();
  }

  void invalidate() { ctx_.invalidate(); }

  void refresh() { phone_.refresh(); }

  /// Called after the one list changed: the rows are shown again
  void contactsChanged() { contactsPage_.refresh(); }

  void manualChanged() { saveContactsFile(); }

  // ---- calls

  void onCallState(SipCallState callState, const String& peer) {
    if (callState == SipCallState::Connected) {
      state_.connectedAtMs = millis();
      lastTickMs_ = state_.connectedAtMs;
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
    // the ringtone of an incoming call, the ringback while the other phone rings
    app_.ringing(callState == SipCallState::Incoming || callState == SipCallState::Ringing,
                 callState == SipCallState::Incoming);
    incoming_.update(callState, peerNameOf(peer));
    refresh();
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
      // The server should push the directory after SUBSCRIBE. If the client was
      // built without TinyJSON support, subscribeDirectory() returns false.
      // In that case keep the phone in editable/manual contacts mode.
      if (!client_.subscribeDirectory() && !state_.directMode) {
        SIP_LOG_WARN("TelephoneGUI", "directory subscription unavailable: keeping local contacts");
        setContactsEditable(true);
      }
      subscribeManualPresence();  // the addresses added by hand (the ones subscribed already are kept)
    }
    refresh();
  }

  /// Starts the SIP client with the configuration in use, once the Wi-Fi is connected: through a
  /// server (from the settings, else found by mDNS) or with direct calls. The contacts are subscribed again.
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
    // the GUI has looked for the server already: Telephone does not search again
    const bool server = app_.begin(cfg, false);
    setDirectMode(!server);
    // the server must answer the REGISTER in time, else the phones call each other directly
    serverConnectUntilMs_ = server ? (millis() + TINYSIP_SERVER_CONNECT_MS) | 1 : 0;
    clientStarted();
  }

  /// The server of the client does not answer: the client starts again with direct calls, and the
  /// phones on the network are found by the phone discovery
  void startDirectFallback() {
    serverConnectUntilMs_ = 0;
    SIP_LOG_WARN("TelephoneGUI", "the SIP server does not answer: direct calls between the phones");
    state_.registered = false;
    state_.registrationCode = 0;
    app_.beginDirect(state_.config);
    setDirectMode(true);
    clientStarted();
  }

  /// The state after the client was started (through a server or direct)
  void clientStarted() {
    state_.clientStarted = true;
    state_.waitingServer = false;
    settings_.setWaiting(false);
    contacts_.clearSubscribed();  // a new client has no subscriptions
    // through a server the presence is subscribed once registered (onRegistration): at the start
    // only the REGISTER goes out, a burst of packets is dropped by the ESP32 while it resolves the
    // server's address (and is then sent twice, with the retransmission)
    if (state_.directMode) subscribeManualPresence();
    contactsChanged();
  }

  /// Starts looking for the SIP server by mDNS (the settings have no server address). The search
  /// runs from update() and lasts at most TINYSIP_SERVER_DISCOVERY_MS from when the Wi-Fi is up.
  void startServerWait() {
    state_.waitingServer = true;
    state_.serverFound = false;
    state_.serverSearchDone = false;
    discoveredServerAddress_.clear();
    state_.clientStarted = false;
    nextServerDiscoverAtMs_ = millis();
    serverWaitUntilMs_ = 0;  // set at the first query: the time without Wi-Fi does not count
    settings_.setWaiting(true);
  }

  /// Stops the search without starting the client (a new configuration is applied)
  void resetServerWait() {
    serverConnectUntilMs_ = 0;  // the client starts again with the new configuration
    state_.waitingServer = false;
    state_.serverSearchDone = false;
    settings_.setWaiting(false);
    nextServerDiscoverAtMs_ = 0;
    serverWaitUntilMs_ = 0;
    discoveredServerAddress_.clear();
    app_.stopServerSearch();
  }

  /// Ends the search without a server (timed out or cancelled): the client starts in direct mode,
  /// and the phones on the network are found by the phone discovery
  void finishServerWait() {
    app_.stopServerSearch();
    state_.waitingServer = false;
    state_.serverSearchDone = true;
    settings_.setWaiting(false);
    discoveredServerAddress_.clear();
    SIP_LOG_INFO("TelephoneGUI", "no SIP server found: direct calls between the phones");
    showPhone();
    startClient();  // waits for the Wi-Fi when it is not connected (setWifiConnected)
  }

  /// One mDNS query for the server: starts the client when it answers, else goes on until the deadline
  /// One step of the server search (from update(), does not wait): the mDNS query is sent every
  /// kServerQueryMs, the answers are read as they arrive. The client starts with the server found,
  /// or without a server once TINYSIP_SERVER_DISCOVERY_MS have passed.
  void tryStartFromDiscovery() {
    if (!state_.waitingServer || !state_.wifi) return;
    const uint32_t now = millis();
    if (serverWaitUntilMs_ == 0) serverWaitUntilMs_ = (now + TINYSIP_SERVER_DISCOVERY_MS) | 1;
    if (sipDue(now, nextServerDiscoverAtMs_)) {
      app_.startServerSearch();  // again: a query or its answer may have been lost
      nextServerDiscoverAtMs_ = now + kServerQueryMs;
    }
    String address;
    if (app_.pollServerSearch(address)) {
      app_.stopServerSearch();
      state_.serverFound = true;
      discoveredServerAddress_ = std::string(address.c_str());
      SIP_LOG_INFO("TelephoneGUI", "server discovered: starting SIP client");
      state_.waitingServer = false;
      settings_.setWaiting(false);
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
        if (discovery_ && std::string(u.name.c_str()) == own) discovery_->setNumber(u.number);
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

  /// Adds a manual address (the Add dialog and the file); false when it is not valid, own or listed already
  bool addContactName(const std::string& name) {
    if (contactProblem(name, "", state_.config.user, contacts_) != nullptr || !contacts_.add(name, kSourceManual)) {
      SIP_LOG_WARN("TelephoneGUI", "contact '" + String(name.c_str()) + "' not added");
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
    if (state_.directMode && discovery_) {
      discovery_->browseNow();
      requested = true;
    }
#endif
    if (state_.clientStarted && state_.registered && client_.refreshDirectory()) requested = true;
    if (!requested) {
      SIP_LOG_WARN("TelephoneGUI", "Discover skipped: no directory/discovery source available");
      return;
    }
    if (contacts_.dropNonManual()) contactsChanged();
  }

  // ---- files: the settings and the addresses added by hand are kept in the files of the application's storage

  void loadSettings() {
    std::string text;
    if (app_.readFile(Telephone::CONFIG_FILE, text)) loadConfig(text.c_str(), text.size());
  }

  void saveSettings() {
    app_.writeFile(Telephone::CONFIG_FILE, [this](Print& out) { saveConfig(out); });
  }

  void loadContactsFile() {
    std::string text;
    if (app_.readFile(Telephone::CONTACTS_FILE, text)) loadContacts(text.c_str(), text.size());
  }

  void saveContactsFile() {
    app_.writeFile(Telephone::CONTACTS_FILE, [this](Print& out) { saveContacts(out); });
  }

  Telephone& app_;
  SipClient& client_;
  TelephoneState state_;     // the phone's state, shared with the pages
  ContactList contacts_;     // the one address list
  TelephoneContext<RGB_T> ctx_;
  tinymd::StatusBar<RGB_T> statusBar_;
  tinymd::StatusIconItem<RGB_T> addressItem_;  // the SIP user name
  tinymd::StatusIconItem<RGB_T> menuItem_{tinymd::drawMenu<RGB_T>};  // the settings: the bar is tapped
  tinymd::TabBar<RGB_T> tabs_;
  PhonePage<RGB_T> phone_;
  ContactsPage<RGB_T> contactsPage_;
  SettingsPage<RGB_T> settings_;
  LogPage<RGB_T> log_;
  MessagesPage<RGB_T> messages_;
  // the text messages of the Messages page, in the file of the storage
  SipFileMessageHistory<decltype(SD_MMC)> messageFile_{SD_MMC, Telephone::MESSAGES_FILE,
                                                       MessagesPage<RGB_T>::kMaxMessages,
                                                       MessagesPage<RGB_T>::kMaxConversations};
  IncomingCallDialog<RGB_T> incoming_;
  bool telephoneActive_ = true;   // setTelephoneActive()
  bool messagesActive_ = false;   // setMessagesActive()
  bool begun_ = false;
  std::vector<int> tabPages_;     // the page of each tab
  int settingsFrom_ = kPagePhone;  // the page shown before the settings: Cancel goes back to it
  bool tabsMarked_ = false;       // the Messages tab shows the unread mark
  bool tabsBuilt_ = false;
#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
  PhoneDiscovery* discovery_ = nullptr;  // attachDiscovery()
#endif
  uint32_t lastTickMs_ = 0;  // the last refresh of the call timer
  uint32_t nextServerDiscoverAtMs_ = 0;
  std::string callbackNumber_;  // the caller of the incoming call, dialed by Call afterwards
  uint32_t serverWaitUntilMs_ = 0;  // the end of the server search (0: not started)
  uint32_t serverConnectUntilMs_ = 0;  // the server must answer the REGISTER by then (0: answered or direct)
  static constexpr uint32_t kServerQueryMs = 1000;  // the mDNS query is repeated this often while searching
  std::string discoveredServerAddress_;
};

}  // namespace tinysip

