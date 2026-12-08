#pragma once
// TelephoneGUI: the phone screen, drawn with TinyMaterialDesign. It is a view: the logic of the phone
// (the settings and contacts, the start of the SIP client, the calls, the presence and the text
// messages, the SipClient, the discovery of the phones, the files, the ringtone) is the Telephone. The
// screen can be created and destroyed while the telephone goes on (e.g. an app of TinyOS).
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
//   a tab: the menu of each page (the icon at the right of its title row) has Settings.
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
//     phone.begin(app.screen(), Bounds(0, 0, app.width(), app.height()));  // begins the telephone too
//     WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
//   }
//   void loop() {
//     telephone.loop();                                     // the phone
//     phone.setWifiConnected(WiFi.status() == WL_CONNECTED);  // the status bar and the telephone
//     phone.update(millis());                               // the screen
//     app.update();
//   }
//
// The telephone installs the callbacks of the client; the screen is its listener while it exists. A
// telephone that outlives the screen (e.g. TinyOS) is begun and run by the sketch: telephone.begin(),
// telephone.setWifiConnected() and telephone.loop(); the screen is created while the phone is shown.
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
 * bar and the tabs of the phone. It is a view of a Telephone (the logic, which
 * goes on without the screen): it is the telephone's listener while it exists.
 * Its public API is the one of the screen: begin(), update(),
 * setWifiConnected(), and the files of the contacts and the settings (passed on
 * to the telephone).
 */
template <typename RGB_T = TINYMD_DEFAULT_RGB_T>
class TelephoneGUI : public TelephoneListener {
 public:
  /// Called after each change of the call state, once the screen has been updated: e.g. for a log or a
  /// test driver
  std::function<void(SipCallState, const String&)> onCallStateChanged;

  /// The screen of a telephone: it shows the telephone's state when it begins and follows it until it is
  /// destroyed. The sketch runs the telephone (telephone.loop()).
  explicit TelephoneGUI(Telephone& telephone)
      : telephone_(telephone),
        client_(telephone.client()),
        state_(telephone.state()),
        contacts_(telephone.contacts()),
        ctx_(telephone),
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
    ctx_.discover = [this]() { telephone_.discoverContacts(); };
    ctx_.applyConfig = [this](const PhoneConfig& cfg) { telephone_.applyConfig(cfg); };
    ctx_.previewRingtone = [this](int index, int volume) { telephone_.previewRingtone(index, volume); };
    ctx_.cancelSettings = [this]() { telephone_.cancelSettings(); };
    ctx_.addContact = [this](const std::string& name) { return telephone_.addContact(name); };
    ctx_.renameContact = [this](const std::string& oldName, const std::string& name) {
      return telephone_.renameContact(oldName, name);
    };
    ctx_.setContactNumbers = [this](const std::string& name, const std::vector<ContactNumber>& numbers) {
      return telephone_.setContactNumbers(name, numbers);
    };
    ctx_.deleteContact = [this](const std::string& name) { telephone_.deleteContact(name); };
  }

  ~TelephoneGUI() override {
    if (telephone_.listener() == this) {
      // the unread messages are counted by the telephone again
      if (begun_) telephone_.setUnread(messages_.unreadByConversation());
      telephone_.setListener(nullptr);
    }
  }

  TelephoneGUI(const TelephoneGUI&) = delete;
  TelephoneGUI& operator=(const TelephoneGUI&) = delete;

  /// The telephone: the logic of the phone
  Telephone& telephone() { return telephone_; }

  /// Shows the Wi-Fi state in the status bar and gives it to the telephone. Call from loop(). The SIP
  /// client starts when the Wi-Fi is connected and the settings are complete.
  void setWifiConnected(bool connected) {
    statusBar_.wifi().setConnected(connected);
    telephone_.setWifiConnected(connected);
  }

  /// Finds the SIP server by mDNS. The discovered address is kept for runtime
  /// use but does not overwrite the user's server field.
  bool discoverServer(uint32_t timeoutMs = 5000) { return telephone_.discoverServer(timeoutMs); }

  /// The telephone: the Phone tab and the calls (default on). Off, the phone has no Phone tab and
  /// refuses the calls that come in (403); a tap on a contact writes a message instead. Call before
  /// begin() (and before the telephone's begin()).
  void setTelephoneActive(bool active) {
    if (begun_) {
      SIP_LOG_WARN("TelephoneGUI", "setTelephoneActive() after begin(): ignored");
      return;
    }
    telephone_.setTelephoneActive(active);
  }
  /// True when the telephone (calls) is active.
  bool isTelephoneActive() const { return telephone_.isTelephoneActive(); }

  /// Text messages: the Messages tab (default off). Off, a message that comes in gets 405. Call before
  /// begin(). See docs/text-messages.md.
  void setMessagesActive(bool active) {
    if (begun_) {
      SIP_LOG_WARN("TelephoneGUI", "setMessagesActive() after begin(): ignored");
      return;
    }
    telephone_.setMessagesActive(active);
  }
  /// True when text messages are active.
  bool isMessagesActive() const { return telephone_.isMessagesActive(); }

  /// The status bar at the top of the screen (the user name and the Wi-Fi; default shown). Hidden, the
  /// pages start at the top of the area (e.g. when the system shows a status bar). Call before begin().
  void setStatusBarVisible(bool visible) { statusBarVisible_ = visible; }

  /// The page ids of showPage() / openPage()
  static constexpr int kPagePhone = 0;
  static constexpr int kPageContacts = 1;
  static constexpr int kPageSettings = 2;
  static constexpr int kPageLog = 3;
  static constexpr int kPageMessages = 4;

  /// Lays the pages out in area and adds them to the screen, and shows the state of the telephone. Call
  /// once. The settings page is shown when the configuration is not complete.
  void begin(tinymd::Screen<RGB_T>& screen, tinymd::Bounds area) {
    ctx_.screen = &screen;
    const int32_t x = area.x;
    const int32_t w = area.w;
    const int32_t tabH = 48;  // the tab bar at the bottom
    const int32_t barH = statusBarVisible_ ? tinymd::StatusBar<RGB_T>::kDefaultHeight : 0;
    const int32_t y = area.y + barH;  // the pages start below the status bar
    const int32_t h = area.h - tabH - barH;
    const tinymd::Bounds pages(x, y, w, h);

    // ---- status bar (top, fixed): the phone's address on the left, Wi-Fi on the right
    if (statusBarVisible_) {
      statusBar_.bounds = tinymd::Bounds(x, area.y, w, barH);
      statusBar_.clock().setVisible(false);
      statusBar_.bluetooth().setVisible(false);
      statusBar_.battery().setVisible(false);
      statusBar_.wifi().setStrength(4);
      statusBar_.wifi().setConnected(telephone_.state().wifi);
      statusBar_.addLeft(addressItem_);
      screen.addFixedWidget(statusBar_);
    }

    // a telephone that the sketch has not begun: the settings, the contacts and the messages of the last run
    if (!telephone_.isBegun()) telephone_.begin();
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

    // ---- tab bar: selects the page. Phone and Messages only when they are active; Settings is opened
    // from the menu of each page
    tabs_ = tinymd::TabBar<RGB_T>(tinymd::Bounds(x, y + h, w, tabH));
    tabPages_.clear();
    if (isTelephoneActive()) tabPages_.push_back(kPagePhone);
    if (isMessagesActive()) tabPages_.push_back(kPageMessages);
    tabPages_.push_back(kPageContacts);
    tabPages_.push_back(kPageLog);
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
    // ---- the notification of a new message on the other pages: above the tab bar
    snackbar_ = tinymd::Snackbar<RGB_T>(tinymd::Bounds(x + 8, y + h - 48, w - 16, 40));
    snackbar_.onAction = [this]() { openNotification(); };
    screen.addWidget(snackbar_);

    // ---- the state of the telephone: from now on the screen follows it
    messages_.setHistory(telephone_.history());  // counts the unread messages (the ones of the last run too)
    telephone_.takeUnread();  // the ones that came in without a screen are in the history: the page counts them
    telephone_.setListener(this);
    updateTabs();
    configChanged();
    contactsModeChanged();
    contactsChanged();
    settings_.setWaiting(state_.waitingServer);
    refresh();
    if (!state_.config.isComplete() || state_.waitingServer) {
      showSettings();
    } else {
      showPhone();
    }
    // a call that rings already (e.g. the screen was opened for it)
    if (state_.callState != SipCallState::Idle) incoming_.update(state_.callState, peerNameOf(state_.peer));
  }

  /// Applies a configuration: shows the phone and starts the client. An incomplete
  /// configuration (no user or no password) keeps the settings page open.
  void applyConfig(const PhoneConfig& cfg) { telephone_.applyConfig(cfg); }

  /// Shows the SIP log page (the last lines of the log)
  void showLog() { showPage(3); }

  /// Shows the settings page with the configuration in use
  void showSettingsPage() { showSettings(); }

  /// Edit mode of the contacts: an Edit icon next to each address (the numbers of a server row, the name
  /// and numbers of a manual one) and a Delete icon next to each manual address. Works in every mode.
  void setContactsEditing(bool editing) { telephone_.setContactsEditing(editing); }

  /// Replaces the manual numbers of a contact (at most kMaxContactNumbers, each with a label). The
  /// server's extension and the number found by discovery are not changed. Returns false if the
  /// contact has no manual source or the list is too long.
  bool setContactNumbers(const std::string& name, const std::vector<ContactNumber>& numbers) {
    return telephone_.setContactNumbers(name, numbers);
  }

  /// Opens the list to pick the number of a contact to call (also used by the screenshot driver)
  void showNumberChooser(const char* name) { contactsPage_.showNumbers(name); }

  /// A tap on the row of a contact (as the Contacts page does): dials it, or lists its numbers
  void tapContact(size_t index) { contactsPage_.tap(index); }

  /// Shows the incoming-call popup for peer, as an incoming call does (used by the screenshot driver:
  /// the screen only, no call)
  void showIncomingCall(const char* peer) {
    state_.callState = SipCallState::Incoming;
    state_.peer = String(peer);
    callStateChanged(SipCallState::Incoming, state_.peer);
  }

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
  void setContactsEditable(bool editable) { telephone_.setContactsEditable(editable); }

  /// True while the contacts are kept in the phone (see setContactsEditable())
  bool isContactEditable() const { return telephone_.isContactEditable(); }

  /// Writes the addresses added by hand (see Telephone::saveContacts())
  bool saveContacts(Print& out) const { return telephone_.saveContacts(out); }

  /// Adds the addresses of a document written by saveContacts() (see Telephone::loadContacts())
  bool loadContacts(const char* json, size_t length) { return telephone_.loadContacts(json, length); }

  /// Loads the contacts from a JSON document held in a String.
  bool loadContacts(const String& json) { return loadContacts(json.c_str(), json.length()); }

  /// Writes the configuration (see Telephone::saveConfig()). The password is plain text in this
  /// document: store it on the device only.
  bool saveConfig(Print& out) const { return telephone_.saveConfig(out); }

  /// Reads a document written by saveConfig() and shows it as the configuration in use. The client
  /// is not started: it starts when the Wi-Fi is connected and config().isComplete().
  /// Returns false, and keeps the current configuration, if the document is malformed.
  bool loadConfig(const char* json, size_t length) { return telephone_.loadConfig(json, length); }

  /// Loads the settings from a JSON document held in a String.
  bool loadConfig(const String& json) { return loadConfig(json.c_str(), json.length()); }

  /// The one address list shown on the Contacts page (see SipContacts.h)
  std::vector<PhoneContact> contactList() const { return telephone_.contactList(); }

  /// Adds an address to the contacts of the phone, in every mode. Returns false if the address is
  /// empty, not a valid user name, this phone's own, or already listed.
  bool addContact(const String& address) { return telephone_.addContact(std::string(address.c_str())); }

  /// The configuration in use (empty until one is applied)
  const PhoneConfig& config() const { return telephone_.config(); }

  /// Direct calls: there is no server. The contacts are then the phone's own list (editable) and
  /// the phones found on the network are listed too. Set to false when a server answers.
  void setDirectMode(bool direct) { telephone_.setDirectMode(direct); }

  /// True when the calls go directly between the phones (no server).
  bool isDirectMode() const { return telephone_.isDirectMode(); }
  /// True while the phone looks for the SIP server by mDNS (the settings page shows "Waiting for SIP server")
  bool isWaitingForServer() const { return telephone_.isWaitingForServer(); }

#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
  /// The phones found on the network by a PhoneDiscovery are listed as contacts, and tapping one dials
  /// it at its address. Call before the discovery's begin(), since the task uses the callbacks set here.
  /// nullptr stops listing them.
  void attachDiscovery(PhoneDiscovery* discovery) { telephone_.attachDiscovery(discovery); }
#endif

  /// Keeps the call timer running and the pages up to date (the telephone runs in its loop()). Call from loop()
  /// with millis().
  void update(uint32_t nowMs) {
    log_.tick(nowMs);
    settings_.tick(nowMs);
    if (isMessagesActive()) messages_.tick(nowMs);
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

  // ---- TelephoneListener: what the telephone tells the screen

  void phoneChanged() override { refresh(); }

  void contactsChanged() override { contactsPage_.refresh(); }

  void contactsModeChanged() override { contactsPage_.layoutMenu(); }

  /// The own name (the status bar) and the settings fields show the configuration in use
  void configChanged() override {
    addressItem_.setText(state_.config.user.c_str());  // the SIP user name, at the left of the status bar
    settings_.fill();
  }

  void waitingChanged(bool waiting) override { settings_.setWaiting(waiting); }

  void showPhoneRequested() override { showPhone(); }

  void showSettingsRequested() override { showSettings(); }

  void settingsCancelled() override { showPage(settingsFrom_); }  // back to the page the settings were opened from

  void callStateChanged(SipCallState callState, const String& peer) override {
    if (callState == SipCallState::Connected) lastTickMs_ = state_.connectedAtMs;
    incoming_.update(callState, peerNameOf(peer));
    refresh();
    if (onCallStateChanged) onCallStateChanged(callState, peer);
  }

  bool messageReceived(const std::string& from, const std::string& text) override {
    if (!isMessagesActive()) return false;
    messages_.received(from, text);
    updateTabs();  // the unread mark
    if (!messages_.view.visible) notifyMessage(MessagesPage<RGB_T>::conversationName(from), text);
    return true;
  }

  /// The notification of a new message shown on the other pages (the snackbar at the bottom)
  const std::string& notification() const { return notification_; }
  /// True while the notification of a new message is shown
  bool isNotificationShown() const { return snackbar_.visible; }
  /// Opens the conversation of the notification (its Open action)
  void openNotification() {
    snackbar_.dismiss();
    if (notificationFrom_.empty()) return;
    showPage(kPageMessages);
    messages_.showConversation(notificationFrom_);
    updateTabs();
  }

  bool messageResult(const std::string& target, int code) override {
    messages_.result(target, code);
    return true;
  }

 private:
  // ---- pages

  /// Shows one page (kPagePhone, kPageContacts, kPageSettings, kPageLog, kPageMessages) and selects its
  /// tab (none for Settings)
  void showPage(int index) {
    if (index == kPagePhone && !isTelephoneActive()) index = kPageMessages;
    if (index == kPageMessages && !isMessagesActive()) index = kPagePhone;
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

  /// A dial display change: the number goes to the display and the phone page is shown. Without the
  /// telephone, the number becomes the address of a message.
  void dial(const std::string& number) {
    if (!isTelephoneActive()) {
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

  // a message came in while another page is shown: "bob: the start of the text", and Open
  void notifyMessage(const std::string& from, const std::string& text) {
    std::string line = from + ": ";
    size_t n = 0;  // the start of the text, one line, whole UTF-8 characters
    for (; n < text.size() && n < kNotificationBytes; n++) {
      if (text[n] == '\n' || text[n] == '\r') break;
    }
    while (n > 0 && n < text.size() && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) n--;
    line += text.substr(0, n);
    if (n < text.size()) line += "...";
    notification_ = line;
    notificationFrom_ = from;
    snackbar_.show(notification_.c_str(), "Open", 5000);
    invalidate();
  }

  Telephone& telephone_;
  SipClient& client_;
  TelephoneState& state_;   // the phone's state (the telephone's), shared with the pages
  ContactList& contacts_;   // the one address list (the telephone's)
  TelephoneContext<RGB_T> ctx_;
  tinymd::StatusBar<RGB_T> statusBar_;
  tinymd::StatusIconItem<RGB_T> addressItem_;  // the SIP user name
  tinymd::TabBar<RGB_T> tabs_;
  PhonePage<RGB_T> phone_;
  ContactsPage<RGB_T> contactsPage_;
  SettingsPage<RGB_T> settings_;
  LogPage<RGB_T> log_;
  MessagesPage<RGB_T> messages_;
  IncomingCallDialog<RGB_T> incoming_;
  tinymd::Snackbar<RGB_T> snackbar_;  // a new message on the other pages
  std::string notification_;          // its text
  std::string notificationFrom_;      // the conversation it opens
  static constexpr size_t kNotificationBytes = 16;  // of the text: the snackbar is one line
  bool begun_ = false;
  bool statusBarVisible_ = true;  // setStatusBarVisible()
  std::vector<int> tabPages_;     // the page of each tab
  int settingsFrom_ = kPagePhone;  // the page shown before the settings: Cancel goes back to it
  bool tabsMarked_ = false;       // the Messages tab shows the unread mark
  bool tabsBuilt_ = false;
  uint32_t lastTickMs_ = 0;  // the last refresh of the call timer
};

}  // namespace tinysip
