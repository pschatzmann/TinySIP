#pragma once
// What the pages and dialogs of the telephone share (TelephoneGUI.h owns them): the state of the phone,
// the contact list and the actions that touch more than one page (show a page, dial a number, change a
// contact). A page reads the state, changes the phone through the Telephone's client, and calls these.

#include <stddef.h>
#include <stdint.h>
#include <functional>
#include <string>
#include <vector>

#include <TinyMaterialDesign.h>

#include "TinySIP/client/SipClient.h"
#include "TinySIP/client/SipContacts.h"
#include "TinySIP/client/Telephone.h"

namespace tinysip {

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
 * @brief Context shared by the pages.
 *
 * The context the pages share: the telephone, its SIP client, the contacts list
 * and the state, and the actions the pages call (show a page, apply the
 * settings, refresh the screen).  TelephoneGUI sets the actions when it begins.
 */
template <typename RGB_T>
class TelephoneContext {
 public:
  /// Connects the pages to the telephone, its client, the contacts and the state.
  TelephoneContext(Telephone& telephone, SipClient& sip, ContactList& list, TelephoneState& phone)
      : app(telephone), client(sip), contacts(list), state(phone) {}

  Telephone& app;
  SipClient& client;
  ContactList& contacts;  // the one address list
  TelephoneState& state;

  /// The screen the pages are shown on (set by begin())
  tinymd::Screen<RGB_T>* screen = nullptr;

  /// Shows a page: 0 phone, 1 contacts, 2 settings, 3 log, 4 messages
  std::function<void(int)> showPage;
  /// The number goes to the dial display, and the phone page is shown
  std::function<void(const std::string&)> dial;
  /// Discover: the server's and the discovered addresses are asked again
  std::function<void()> discover;
  /// Applies a configuration (Save on the settings page)
  std::function<void(const PhoneConfig&)> applyConfig;
  /// Cancel on Settings (abort background waiting when active)
  std::function<void()> cancelSettings;
  /// Plays a ringtone (index, volume in percent) for a moment: the choice on the settings page
  std::function<void(int, int)> previewRingtone;
  /// Adds a manual address; false when it is not valid, own or listed already
  std::function<bool(const std::string&)> addContact;
  /// Renames a manual address; false when the new name is not valid
  std::function<bool(const std::string&, const std::string&)> renameContact;
  /// Replaces the manual numbers of an address; false when they are not valid
  std::function<bool(const std::string&, const std::vector<ContactNumber>&)> setContactNumbers;
  /// Takes the manual part of an address away
  std::function<void(const std::string&)> deleteContact;
  /// Shows the tab titles again (e.g. the unread mark of Messages)
  std::function<void()> updateTabs;
  /// Opens the settings page (it is not a tab: the Contacts menu opens it)
  std::function<void()> showSettings;

  /// Asks the screen to redraw
  void invalidate() {
    if (screen) screen->invalidate();
  }
};

}  // namespace tinysip
