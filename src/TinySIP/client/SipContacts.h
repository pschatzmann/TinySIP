#pragma once
// The one address list of a phone. Every address is one row, and every row keeps a bitmask of the
// sources it came from:
//   kSourceServer     the server's user directory (number, online),
//   kSourceDiscovery  a phone found on the network (number, address, port; expires when not heard),
//   kSourceManual     an address added by hand (editable).
// A source changes only its own bits: setDirectory() replaces the server rows, discovered() and
// expireDiscovered() the discovery rows, add() and remove() the manual ones. A row without sources
// is removed. The list is sorted by name and holds at most maxRows rows. This phone's own name can
// have server or discovery rows (its own number is listed) but is never added by hand.
//
// The list is updated from two threads: the GUI and the discovery task (see SipPhones.h). Every
// public method takes a LockGuard on the list's mutex, and rows() returns a copy, so no reference
// into the list is used outside the lock.

#include <stddef.h>
#include <Arduino.h>
#include <stdint.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "TinySIP/SipDirectory.h"
#include "TinySIP/client/SipPhones.h"

#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
#define TINYSIP_LIST_LOCK audio_tools::LockGuard list_guard_(mutex_)
#else
#define TINYSIP_LIST_LOCK
#endif

namespace tinysip {

/// Bits of PhoneContact::sources
constexpr uint8_t kSourceServer = 1;     // the server's user directory
constexpr uint8_t kSourceDiscovery = 2;  // found on the network by discovery
constexpr uint8_t kSourceManual = 4;     // added by hand in the phone
constexpr uint8_t kSourceOwn = 8;        // this phone's own name, from the settings (read-only)

/// The sources as text, in the order Server, Discovery, Manual, Own; "none" when there are none
inline std::string sourceNames(uint8_t sources) {
  std::string text;
  auto add = [&text](const char* word) {
    if (!text.empty()) text += ", ";
    text += word;
  };
  if (sources & kSourceServer) add("Server");
  if (sources & kSourceDiscovery) add("Discovery");
  if (sources & kSourceManual) add("Manual");
  if (sources & kSourceOwn) add("Own");
  return text.empty() ? std::string("none") : text;
}

/// Most manual numbers of one contact (home, work, mobile)
constexpr size_t kMaxContactNumbers = 3;

/// The form a number is dialed in. A telephone number (digits, +, spaces, brackets and hyphens) loses
/// the spaces, brackets and hyphens: "+49 (30) 12-34" is dialed as "+49301234". Anything else (a user
/// name such as "bob-mobile", or user@address) is dialed as typed. The number as typed is kept for display.
inline std::string dialForm(const std::string& number) {
  bool telephone = false;
  for (char c : number) {
    if (c >= '0' && c <= '9') {
      telephone = true;
    } else if (c != '+' && c != ' ' && c != '(' && c != ')' && c != '-') {
      return number;
    }
  }
  if (!telephone) return number;
  std::string out;
  for (char c : number) {
    if (c != ' ' && c != '(' && c != ')' && c != '-') out += c;
  }
  return out;
}

/**
 * @brief One number of a contact.
 *
 * One number of a contact: a label (home, work, mobile, ...), the number, and
 * what a call dials for it.  The extension the server assigned and a number
 * found by discovery are not editable.
 */
struct ContactNumber {
  std::string label;
  std::string number;
  std::string dial;      // what a call dials for this number (see PhoneContact::dialTarget())
  uint8_t source = 0;    // kSourceServer, kSourceDiscovery or kSourceManual
  size_t index = 0;      // kSourceManual: its position in PhoneContact::manual

  /// True when the label and the number are equal.
  bool operator==(const ContactNumber& o) const { return label == o.label && number == o.number; }
  /// True when the label or the number differ.
  bool operator!=(const ContactNumber& o) const { return !(*this == o); }
};

/**
 * @brief One row of the address list.
 *
 * One row of the address list: a name, its numbers, and the sources the row
 * came from (server, discovery, manual, own) as a bit mask.  The fields of a
 * source are set only while the row has that source's bit.
 */
struct PhoneContact {
  std::string name;
  uint8_t sources = 0;           // bitmask of kSourceServer, kSourceDiscovery, kSourceManual
  std::string serverNumber;      // kSourceServer: the extension in the directory
  bool serverOnline = false;     // kSourceServer: registered at the server now
  std::string discoveredNumber;  // kSourceDiscovery: the number the phone announced
  IPAddress address;             // kSourceDiscovery: where the phone listens
  uint16_t port = 0;             // kSourceDiscovery: its SIP port
  uint32_t discoveredAt = 0;     // kSourceDiscovery: millis() when it was last heard
  bool subscribed = false;       // presence is subscribed for this address (kept by the application)
  std::vector<ContactNumber> manual;  // kSourceManual: the numbers added by hand (none: the name is dialed)

  /// True when the contact comes from source (a bit of the sources mask).
  bool has(uint8_t source) const { return (sources & source) != 0; }

  /// The phone number: the server's, else the one the phone announced (empty if none)
  std::string number() const { return serverNumber.empty() ? discoveredNumber : serverNumber; }

  /// Online: registered at the server, or on the network
  bool isOnline() const { return (has(kSourceServer) && serverOnline) || has(kSourceDiscovery); }

  /// The numbers in dialing order: the one found by discovery, the server's extension, then the manual
  /// numbers. A manual contact without manual numbers has its name as its number.
  std::vector<ContactNumber> numbers() const {
    std::vector<ContactNumber> out;
    if (has(kSourceDiscovery)) {
      ContactNumber n;
      n.label = "found";
      n.number = discoveredNumber;
      n.dial = name + "@" + std::string(address.toString().c_str()) + ":" + std::to_string(port);
      n.source = kSourceDiscovery;
      out.push_back(n);
    }
    if (has(kSourceServer)) {
      ContactNumber n;
      n.label = "extension";
      n.number = serverNumber;
      n.dial = name;  // the server routes it
      n.source = kSourceServer;
      out.push_back(n);
    }
    if (has(kSourceManual)) {
      if (manual.empty()) {
        ContactNumber n;
        n.number = name;
        n.dial = name;
        n.source = kSourceManual;
        out.push_back(n);
      }
      for (size_t i = 0; i < manual.size(); i++) {
        ContactNumber n = manual[i];
        n.dial = dialForm(n.number);
        n.source = kSourceManual;
        n.index = i;
        out.push_back(n);
      }
    }
    return out;
  }

  /// What a call dials for the first number (see numbers()); the name if there is none. A number found
  /// by discovery is dialed as name@ip:port, the others by name (the server routes them) or as typed.
  std::string dialTarget() const {
    const std::vector<ContactNumber> list = numbers();
    return list.empty() ? name : list.front().dial;
  }

  // the fields that the screen and the tests compare (not discoveredAt or subscribed)
  /// True when the contacts have the same name and numbers.
  bool operator==(const PhoneContact& o) const {
    return name == o.name && sources == o.sources && serverNumber == o.serverNumber &&
           serverOnline == o.serverOnline && discoveredNumber == o.discoveredNumber && address == o.address &&
           port == o.port && manual == o.manual;
  }
  /// True when the contacts differ.
  bool operator!=(const PhoneContact& o) const { return !(*this == o); }
};

/**
 * @brief The one address list of the phone, the rows the contacts page shows.
 *
 * The sources add and remove their rows: the server directory, the discovery,
 * the manual contacts and the phone's own number. takeChanged() tells the GUI
 * when the list changed.
 */
class ContactList {
 public:
  /// Creates the list for the user own, with at most maxRows contacts.
  ContactList(const std::string& own, size_t maxRows) : own_(own), maxRows_(maxRows) {}

  /// The rows, sorted by name (a copy: the discovery task may change the list meanwhile)
  std::vector<PhoneContact> rows() const {
    TINYSIP_LIST_LOCK;
    return rows_;
  }

  /// True when a contact has this name.
  bool isListed(const std::string& name) const {
    TINYSIP_LIST_LOCK;
    return findRow(name) != nullptr;
  }

  /// True if the row of name has the source bit
  bool has(const std::string& name, uint8_t source) const {
    TINYSIP_LIST_LOCK;
    const PhoneContact* r = findRow(name);
    return r != nullptr && r->has(source);
  }

  /// Sets this phone's own name. It is listed with the own source (read-only), and the server and the
  /// discovery add its number when they know it. The row of the former name loses the own source.
  void setOwn(const std::string& own) {
    TINYSIP_LIST_LOCK;
    for (auto& r : rows_) {
      if (nameEquals(r.name, own_)) r.sources &= static_cast<uint8_t>(~kSourceOwn);
    }
    own_ = own;
    if (!own_.empty()) {
      if (PhoneContact* r = findOrAdd(own_, kSourceOwn)) {
        r->name = own_;
        r->sources |= kSourceOwn;
      }
    }
    finish(true);
  }

  /// Records that presence is subscribed for the row of name (the application does the subscribing)
  void setSubscribed(const std::string& name, bool on) {
    TINYSIP_LIST_LOCK;
    for (auto& r : rows_) {
      if (nameEquals(r.name, name)) r.subscribed = on;
    }
  }

  /// Forgets the presence subscriptions (a new client has none).
  void clearSubscribed() {
    TINYSIP_LIST_LOCK;
    for (auto& r : rows_) r.subscribed = false;
  }

  /// The server's users become the server rows: the rows without a user lose the server source.
  /// Returns true if the list changed.
  bool setDirectory(const std::vector<DirectoryUser>& users) {
    TINYSIP_LIST_LOCK;
    bool changed = false;
    for (auto& r : rows_) {
      if (r.has(kSourceServer) && !findUser(users, r.name)) {
        clearSource(r, kSourceServer);
        changed = true;
      }
    }
    for (const auto& u : users) {
      PhoneContact* r = findOrAdd(std::string(u.name.c_str()), kSourceServer);
      if (r == nullptr) continue;
      const std::string number(u.number.c_str());
      changed = changed || !r->has(kSourceServer) || r->serverNumber != number || r->serverOnline != u.online;
      r->sources |= kSourceServer;
      r->serverNumber = number;
      r->serverOnline = u.online;
    }
    return finish(changed);
  }

  /// A phone answered discovery at time nowMs: its row gets the discovery source and the address
  /// (the row is added if it is new). Returns true if the list changed.
  bool discovered(const PhoneInfo& p, uint32_t nowMs) {
    TINYSIP_LIST_LOCK;
    PhoneContact* r = findOrAdd(std::string(p.name.c_str()), kSourceDiscovery);
    if (r == nullptr) return false;
    const std::string number(p.number.c_str());
    const bool changed = !r->has(kSourceDiscovery) || r->discoveredNumber != number || r->address != p.address ||
                         r->port != p.port;
    r->sources |= kSourceDiscovery;
    r->discoveredNumber = number;
    r->address = p.address;
    r->port = p.port;
    r->discoveredAt = nowMs;
    return finish(changed);
  }

  /// Takes the discovery source from the phones not heard for maxAgeMs (PhoneDiscovery::expireMs()).
  /// Returns true if the list changed.
  bool expireDiscovered(uint32_t nowMs, uint32_t maxAgeMs) {
    TINYSIP_LIST_LOCK;
    bool changed = false;
    for (auto& r : rows_) {
      if (r.has(kSourceDiscovery) && nowMs - r.discoveredAt > maxAgeMs) {
        clearSource(r, kSourceDiscovery);
        changed = true;
      }
    }
    return finish(changed);
  }

  /// Takes the discovery source from every row (discovery stopped). Returns true if the list changed.
  bool forgetDiscovered() {
    TINYSIP_LIST_LOCK;
    bool changed = false;
    for (auto& r : rows_) {
      if (r.has(kSourceDiscovery)) {
        clearSource(r, kSourceDiscovery);
        changed = true;
      }
    }
    return finish(changed);
  }

  /// Discover: the server's and the discovered sources are taken from every row; the rows left
  /// without a source (the server's and discovered addresses) are removed, the manual ones stay.
  bool dropNonManual() {
    TINYSIP_LIST_LOCK;
    bool changed = false;
    for (auto& r : rows_) {
      if (r.has(kSourceServer)) {
        clearSource(r, kSourceServer);
        changed = true;
      }
      if (r.has(kSourceDiscovery)) {
        clearSource(r, kSourceDiscovery);
        changed = true;
      }
    }
    return finish(changed);
  }

  /// Adds the source to the row of name (manual: the address typed by the user). Returns false if the
  /// name is empty, this phone's own (manual source only), or the list is full.
  bool add(const std::string& name, uint8_t source) {
    TINYSIP_LIST_LOCK;
    if (source == kSourceManual && name == own_) return false;  // the own name is never added by hand
    PhoneContact* r = findOrAdd(name, source);
    if (r == nullptr) return false;
    r->sources |= source;
    finish(true);
    return true;
  }

  /// Takes the source from the row of name; the row is removed when it has no source left
  void remove(const std::string& name, uint8_t source) {
    TINYSIP_LIST_LOCK;
    for (auto& r : rows_) {
      if (nameEquals(r.name, name)) clearSource(r, source);
    }
    finish(true);
  }

  /// Replaces the manual numbers of the row of name (at most kMaxContactNumbers). Any row can get
  /// numbers: the server's, the discovered and the own rows keep their names and their own numbers, and
  /// the numbers are the manual part of the row (the manual source). Without numbers the manual source
  /// is taken away again, unless the row has no other source (then it stays a manual name that dials
  /// itself). Returns true if the list changed.
  bool setManualNumbers(const std::string& name, const std::vector<ContactNumber>& list) {
    TINYSIP_LIST_LOCK;
    if (list.size() > kMaxContactNumbers) return false;
    for (auto& r : rows_) {
      if (!nameEquals(r.name, name)) continue;
      std::vector<ContactNumber> numbers;
      for (size_t i = 0; i < list.size(); i++) {
        ContactNumber n = list[i];
        n.dial = dialForm(n.number);
        n.source = kSourceManual;
        n.index = i;
        numbers.push_back(n);
      }
      // without numbers, a row with other sources loses the manual source; a manual-only row stays
      const bool dropManual = numbers.empty() && (r.sources & ~kSourceManual) != 0;
      const uint8_t sources = dropManual ? static_cast<uint8_t>(r.sources & ~kSourceManual)
                                         : static_cast<uint8_t>(r.sources | kSourceManual);
      if (sources == r.sources && numbers == r.manual) return false;
      r.sources = sources;
      r.manual = dropManual ? std::vector<ContactNumber>() : numbers;
      finish(true);
      return true;
    }
    return false;
  }

  /// True when caller (the user of an incoming call's From) is a contact: a row added by hand or one of
  /// the server's directory, with this name or (by hand) this number. A phone only found by discovery
  /// does not count, nor does this phone's own name.
  bool isKnownCaller(const std::string& caller) const {
    TINYSIP_LIST_LOCK;
    if (caller.empty()) return false;
    const std::string dialed = dialForm(caller);
    for (const auto& r : rows_) {
      if (!r.has(kSourceManual) && !r.has(kSourceServer)) continue;
      if (nameEquals(r.name, caller)) return true;
      if (r.has(kSourceServer) && !r.serverNumber.empty() && r.serverNumber == dialed) return true;
      for (const auto& n : r.manual) {
        if (!n.number.empty() && dialForm(n.number) == dialed) return true;
      }
    }
    return false;
  }

  /// True if a manual row can be added for name: it is not empty, not this phone's own, and the row
  /// exists or the list has room
  bool canAdd(const std::string& name) const {
    TINYSIP_LIST_LOCK;
    return !name.empty() && !nameEquals(name, own_) && (findRow(name) != nullptr || rows_.size() < maxRows_);
  }

  /// True once after each change made by the discovery task or the GUI; reading clears it
  bool takeChanged() {
    TINYSIP_LIST_LOCK;
    const bool changed = changed_;
    changed_ = false;
    return changed;
  }

 private:
  // The helpers below are called with the lock held (they never lock themselves).

  const PhoneContact* findRow(const std::string& name) const {
    for (const auto& r : rows_) {
      if (nameEquals(r.name, name)) return &r;
    }
    return nullptr;
  }

  // the row of a name, added at the end when it is new; nullptr when the name is refused or the list is full.
  // The phone's own name is refused only for the manual source.
  PhoneContact* findOrAdd(const std::string& name, uint8_t source) {
    for (auto& r : rows_) {
      if (nameEquals(r.name, name)) return &r;
    }
    if (name.empty() || (source == kSourceManual && nameEquals(name, own_)) || rows_.size() >= maxRows_) {
      return nullptr;
    }
    rows_.push_back(PhoneContact());
    rows_.back().name = name;
    return &rows_.back();
  }

  static bool findUser(const std::vector<DirectoryUser>& users, const std::string& name) {
    for (const auto& u : users) {
      if (nameEquals(name, std::string(u.name.c_str()))) return true;
    }
    return false;
  }

  static bool nameEquals(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
      const unsigned char ac = static_cast<unsigned char>(a[i]);
      const unsigned char bc = static_cast<unsigned char>(b[i]);
      if (std::tolower(ac) != std::tolower(bc)) return false;
    }
    return true;
  }

  // takes one source from a row, with the fields that belong to it
  static void clearSource(PhoneContact& r, uint8_t source) {
    r.sources &= static_cast<uint8_t>(~source);
    if (source == kSourceServer) {
      r.serverNumber.clear();
      r.serverOnline = false;
    } else if (source == kSourceDiscovery) {
      r.discoveredNumber.clear();
      r.address = IPAddress();
      r.port = 0;
      r.discoveredAt = 0;
    } else if (source == kSourceManual) {
      r.manual.clear();
    }
  }

  // drops the rows without a source, keeps the list sorted, records a change
  bool finish(bool changed) {
    rows_.erase(std::remove_if(rows_.begin(), rows_.end(), [](const PhoneContact& r) { return r.sources == 0; }),
                rows_.end());
    std::sort(rows_.begin(), rows_.end(),
              [](const PhoneContact& a, const PhoneContact& b) { return a.name < b.name; });
    if (changed) changed_ = true;
    return changed;
  }

  std::string own_;
  size_t maxRows_;
  std::vector<PhoneContact> rows_;
  bool changed_ = false;
#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
  mutable audio_tools::Mutex mutex_;
#endif
};

}  // namespace tinysip
