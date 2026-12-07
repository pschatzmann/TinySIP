#pragma once
// What the pages and dialogs of the telephone share (TelephoneGUI.h owns them): the telephone with the
// state of the phone and the contact list (Telephone.h), and the actions that touch more than one page
// (show a page, dial a number, change a contact). A page reads the state, changes the phone through the
// Telephone's client, and calls these.

#include <stddef.h>
#include <stdint.h>
#include <functional>
#include <string>
#include <vector>

#include <TinyMaterialDesign.h>

#include "TinySIP/client/SipClient.h"
#include "TinySIP/client/SipContacts.h"
#include "TinySIP/client/Telephone.h"  // TelephoneState, peerNameOf(), contactProblem()

namespace tinysip {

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
  /// Connects the pages to the telephone: its client, the contacts and the state.
  explicit TelephoneContext(Telephone& phone)
      : telephone(phone), client(phone.client()), contacts(phone.contacts()), state(phone.state()) {}

  Telephone& telephone;  // the logic of the phone, which goes on without the screen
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
