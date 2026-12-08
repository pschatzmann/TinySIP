#pragma once
// SIP server: registrar + stateful proxy over UDP (RFC 3261 sections 10 and 16).
//
//  - REGISTER: stores the bindings (address of record -> contact and the source
//    address/port of the request). With setAuthRequired(true) the client must
//    answer a digest challenge with the password of its user (see addUser()).
//  - SUBSCRIBE (Event: presence): the server keeps the subscription and sends
//    NOTIFY with a PIDF document (open when the user is registered, else closed)
//    at once, on every change of a registration and when the subscription ends.
//  - SUBSCRIBE sip:directory@<domain> (Event: directory, Accept: application/json): the user
//    directory as a JSON document (name, number, online), sent on each change (SipDirectory.h)
//  - INVITE / ACK / BYE / CANCEL / OPTIONS / ...: routed by the user part of the
//    Request-URI to the registered binding. Responses are routed back through
//    the server transactions, so the clients never need to be reachable directly.
//
// Single SIP domain. All requests are forwarded to the source address the
// client registered from (NAT friendly), like an RFC 3581 rport server.

#include "TinySIP/SipLogger.h"
#include <stddef.h>
#include <stdint.h>
#include <Arduino.h>
#include <TinyMDNS.h>
#include <functional>
#include <optional>
#include <string>

#include "TinySIP/SipConfig.h"
#include "TinySIP/SipDigest.h"
#include "TinySIP/server/SipIvr.h"
#include "TinySIP/SipMD5.h"
#include "TinySIP/SipMessage.h"
#include "TinySIP/SipTransaction.h"
#include "TinySIP/SipTransport.h"
#include "TinySIP/SipUri.h"
#include "TinySIP/SipUtil.h"

// The accounts, the registrations and the user directory as JSON (TinyJSON, SipDirectory.h).
#include "TinySIP/SipDirectory.h"
#include "TinySIP/server/SipMessageStore.h"

namespace tinysip {

/**
 * @brief SIP registrar and proxy (RFC 3261).
 *
 * The SIP registrar and proxy (RFC 3261).  It authenticates the phones, keeps
 * their registrations, and routes calls, presence and transfers between them.
 * It also serves the trunk to a provider and the auto reply. Call loop()
 * regularly; the accounts, the settings and the registrations are read and
 * written with the save and load functions.
 */
class SipServer {
 public:
  /// Called when a phone registers or leaves (registered is false).
  using RegistrationCallback =
      std::function<void(const String& user, bool registered, IPAddress ip, uint16_t port)>;
  /// Called for each request that is routed between the phones.
  using RoutedCallback =
      std::function<void(const String& method, const String& fromUser, const String& toUser)>;

  /// Opens the SIP socket on port. domain is the host name / IP advertised in
  /// the Via headers (e.g. "192.168.1.10"). The digest realm is set by setRealm().
  bool begin(UDP& udp, uint16_t port, const String& domain) {
    if (!transport.begin(udp, port)) return false;
    this->port = port;
    this->domain = domain;
    secret = sipRandomTag() + sipRandomTag();
    SipClock::begin();  // the age of the stored text messages (NTP on the ESP32, once)
    SIP_LOG_INFO("SipServer", "start on port " + String(port) + ", domain " + domain);
    for (auto& b : bindings) b.used = false;
    for (auto& s : subscriptions) s.used = false;
    return true;
  }

  /// Stops the server and closes its socket.
  void end() { transport.end(); }

  /// Longest user name: the directory document stores names in TINYSIP_JSON_TEXT_MAX bytes
  static constexpr size_t kMaxUserName = TINYSIP_JSON_TEXT_MAX - 1;

  /// Adds (or changes the password of) a user that may register. The server gives the account
  /// the lowest free number. Returns false when there is no room, no free number, or the name
  /// is too long. The password itself is not kept: only HA1 = MD5(user:realm:password).
  bool addUser(const String& user, const String& password) {
    return addAccount(user, password, String());
  }

  /// Adds (or changes the password of) a user with the given extension; an empty extension
  /// gives the lowest free number instead.
  bool addAccount(const String& user, const String& password, const String& extension) {
    String userPassword = password;
    userPassword.trim();
    String userName = user;
    userName.trim();
    // the digest is computed with the name as the account has it (an existing account keeps its spelling)
    if (const User* existing = findUser(userName)) userName = existing->name;
    return putAccount(userName, SipDigest::computeHa1(userName, realm, userPassword), extension);
  }

  /// Adds (or changes) an account with its HA1 (MD5(user:realm:password), see SipDigest::computeHa1())
  /// instead of the password: for accounts that were saved by saveUsers().
  bool addAccountHa1(const String& user, const String& ha1, const String& extension) {
    if (!SipDigest::isHa1(ha1)) {
      SIP_LOG_ERROR("SipServer", "user " + user + ": the ha1 is not 32 hex digits");
      return false;
    }
    String lower = ha1;
    lower.toLowerCase();
    return putAccount(user, lower, extension);
  }

  /// Changes an existing account, as the server screen's Edit user does: a new password (empty: the
  /// password stays, the server cannot show it), and a new extension (empty: it stays). false when the
  /// account does not exist or the extension is not valid or taken.
  bool editAccount(const String& user, const String& password, const String& extension) {
    if (!findUser(user)) return false;
    String newPassword = password;
    newPassword.trim();
    String newExtension = extension;
    newExtension.trim();
    if (newPassword.length() == 0) {
      return newExtension.length() == 0 || setExtension(user, newExtension);
    }
    return addAccount(user, newPassword, newExtension);
  }

  /// True when password is the password of user (it gives the HA1 that is kept)
  bool checkPassword(const String& user, const String& password) const {
    const User* u = findUser(user);
    if (!u) return false;
    String userPassword = password;
    userPassword.trim();
    return SipDigest::computeHa1(u->name, realm, userPassword).equalsIgnoreCase(u->ha1);
  }

  /// The digest realm (default TINYSIP_REALM). The accounts keep HA1, which depends on the realm: set
  /// it before the accounts are added or loaded. Accounts that exist then can no longer register
  /// (their HA1 is for the old realm) until they get a password again.
  void setRealm(const String& realmName) {
    if (realmName == realm) return;
    if (userCount() > 0) {
      SIP_LOG_WARN("SipServer", "realm changed to '" + realmName + "': the " + String(userCount()) +
                                    " account(s) need their passwords again");
    }
    realm = realmName;
  }
  /// The digest realm.
  const String& realmName() const { return realm; }

 private:
  // adds or changes the account name with its HA1
  bool putAccount(const String& user, const String& ha1, const String& extension) {
    String userName = user;
    userName.trim();
    String userExtension = extension;
    userExtension.trim();

    if (userName.length() == 0 || userName.length() > kMaxUserName) {
      SIP_LOG_ERROR("SipServer", "user name '" + userName + "' is empty or longer than " +
                                     String(kMaxUserName) + " bytes");
      return false;
    }
    if (userExtension.length() && !isValidExtension(userExtension)) {
      SIP_LOG_ERROR("SipServer", "extension '" + userExtension + "' is not digits only");
      return false;
    }
    if (userExtension.length()) {
      const User* other = findUserByExtension(userExtension);
      if (other && !sameUser(other->name, userName)) {
        SIP_LOG_ERROR("SipServer", "extension " + userExtension + " is already used");
        return false;
      }
    }
    User* slot = nullptr;
    for (auto& u : users) {
      if (u.used && sameUser(u.name, userName)) {
        bool changed = false;
        if (u.ha1 != ha1) {
          u.ha1 = ha1;
          changed = true;
        }
        if (userExtension.length() && u.extension != userExtension) {
          u.extension = userExtension;
          directoryChanged(millis());
          changed = true;
        }
        if (changed) usersVersion++;
        return true;
      }
      if (!u.used && !slot) slot = &u;
    }
    if (!slot) return false;
    slot->used = true;
    slot->name = userName;
    slot->ha1 = ha1;
    slot->extension = String();
    // the lowest free number, unless the caller gives one
    slot->extension = userExtension.length() ? userExtension : freeExtension();
    if (slot->extension.length() == 0) {
      slot->used = false;
      SIP_LOG_ERROR("SipServer", "no free extension for " + userName);
      return false;
    }
    usersVersion++;
    directoryChanged(millis());
    return true;
  }

 public:
  /// Removes an account (and its current registration), false when the user does not exist.
  bool removeAccount(const String& user) {
    String userName = user;
    userName.trim();
    for (auto& u : users) {
      if (!u.used || !sameUser(u.name, userName)) continue;
      u.used = false;
      u.name = String();
      u.ha1 = String();
      u.extension = String();
      removeBinding(userName);
      dropStored(userName);
      usersVersion++;
      directoryChanged(millis());
      SIP_LOG_INFO("SipServer", "account removed: " + userName);
      return true;
    }
    return false;
  }

  /// Digits only, at least one
  static bool isValidExtension(const String& extension) {
    if (extension.length() == 0) return false;
    for (unsigned i = 0; i < extension.length(); i++) {
      if (extension.charAt(i) < '0' || extension.charAt(i) > '9') return false;
    }
    return true;
  }

  /// The lowest free number of extensionLength digits, or "" when all of them are taken
  String freeExtension() const {
    unsigned long first = 1;
    for (size_t i = 1; i < extensionLength; i++) first *= 10;  // 100 for three digits, at most 10^8
    for (unsigned long n = first; n < first * 10; n++) {
      String digits(n);
      if (!findUserByExtension(digits)) return digits;
    }
    return String();
  }

  /// false (default): any REGISTER is accepted. true: REGISTER must be authenticated with the password of the user
  void setAuthRequired(bool required) {
    if (authRequired != required) settingsVersion++;
    authRequired = required;
  }
  /// True when the requests of unknown users need a password.
  bool isAuthRequired() const { return authRequired; }

  /// true (default): a REGISTER for an unknown user with a digest challenge answer and the
  /// header "X-TinySIP-Password" creates the account with that password. The
  /// password travels in plain text: use it on a trusted network only.
  /// Needs setAuthRequired(true). false: accounts are added by addUser() / loadUsers() only.
  void setSelfRegistration(bool on) {
    if (selfRegistration != on) settingsVersion++;
    selfRegistration = on;
  }
  /// True when a phone may create its own account by registering.
  bool isSelfRegistration() const { return selfRegistration; }

  /// The port and domain given to begin()
  uint16_t listenPort() const { return port; }
  /// The SIP domain of the server.
  const String& domainName() const { return domain; }

  /// Writes the accounts as {"realm":"tinysip","users":[{"name":"alice","ha1":"...","extension":"100"}, ...]}:
  /// HA1 = MD5(name:realm:password), not the password. Returns false when the output failed.
  bool saveUsers(Print& out) const {
    PrintJsonSink sink(out);
    TinyJSON::Writer w(sink);
    w.beginObject();
    w.write("realm", realm.c_str());
    w.beginArray("users");
    for (const auto& u : users) {
      if (!u.used) continue;
      w.beginObject();
      w.write("name", u.name.c_str());
      w.write("ha1", u.ha1.c_str());
      if (u.extension.length()) w.write("extension", u.extension.c_str());
      w.endObject();
    }
    w.endArray();
    w.endObject();
    return sink.isOk();
  }

  /// Adds the accounts of a document written by saveUsers(): {"realm", "users":[{"name", "ha1",
  /// "extension"}, ...]}, or written by hand with "password" in place of "ha1" (it is turned into
  /// the HA1). An "ha1" is valid only for the realm it was made with: a document with another
  /// "realm" is refused. The order of the fields inside a user does not matter. Users with an
  /// extension are added first, so the automatic numbering never takes a number of the document.
  /// Returns false when the document is malformed or a user does not fit (users added before
  /// the error are kept).
  bool loadUsers(const char* json, size_t length) {
    /**
     * @brief A user of the accounts document.
     *
     * A user of the accounts document, read before it is added to the accounts:
     * its fields, and which of them the document had.
     */
    struct Entry {
      String name;
      String password;
      String ha1;
      String extension;
      bool hasName = false;
      bool hasPassword = false;
      bool hasHa1 = false;
      bool hasExtension = false;
    };
    std::vector<Entry> entries;
    Entry pending;
    bool ok = true;
    String docRealm;
    bool hasRealm = false;
    auto text = [](const TinyJSON::Value& v, String& out) {
      char buf[TINYSIP_JSON_TEXT_MAX];
      if (!v.decode(buf, sizeof(buf)).ok()) return false;
      out = buf;
      return true;
    };
    auto onName = [&](const TinyJSON::Value& v) {
      if (pending.hasName || !text(v, pending.name)) {
        ok = false;
        return;
      }
      pending.hasName = true;
    };
    auto onPassword = [&](const TinyJSON::Value& v) {
      if (pending.hasPassword || !text(v, pending.password)) {
        ok = false;
        return;
      }
      pending.hasPassword = true;
    };
    auto onHa1 = [&](const TinyJSON::Value& v) {
      if (pending.hasHa1 || !text(v, pending.ha1)) {
        ok = false;
        return;
      }
      pending.hasHa1 = true;
    };
    auto onRealm = [&](const TinyJSON::Value& v) {
      if (hasRealm || !text(v, docRealm)) {
        ok = false;
        return;
      }
      hasRealm = true;
    };
    auto onExtension = [&](const TinyJSON::Value& v) {
      if (pending.hasExtension || !text(v, pending.extension)) {
        ok = false;
        return;
      }
      pending.hasExtension = true;
    };
    // fires for each element of "users": at its start (ignored) and at its end, when the user is
    // complete
    auto onUser = [&](const TinyJSON::Value& v) {
      if (v.type() == TinyJSON::Type::ObjectStart) return;
      // a user has either a password or an ha1
      if (v.type() != TinyJSON::Type::ObjectEnd || !pending.hasName || pending.hasPassword == pending.hasHa1) {
        ok = false;
        return;
      }
      entries.push_back(pending);
      pending = Entry();
    };
    TinyJSON::Reader reader;
    reader.on("users[].name", onName);
    reader.on("users[].password", onPassword);
    reader.on("users[].ha1", onHa1);
    reader.on("realm", onRealm);
    reader.on("users[].extension", onExtension);
    reader.on("users[]", onUser);
    if (!reader.parse(json, length).ok()) {
      SIP_LOG_ERROR("SipServer", "users: malformed JSON");
      return false;
    }
    if (!ok) {
      SIP_LOG_ERROR("SipServer", "users: a user is incomplete or malformed");
      return false;
    }
    if (hasRealm && docRealm != realm) {
      bool anyHa1 = false;
      for (const auto& e : entries) anyHa1 = anyHa1 || e.hasHa1;
      if (anyHa1) {
        SIP_LOG_ERROR("SipServer", "users: saved for realm '" + docRealm + "', the server's is '" + realm +
                                       "': the accounts need their passwords again");
        return false;
      }
    }
    auto add = [this](const Entry& e, const String& extension) {
      return e.hasHa1 ? addAccountHa1(e.name, e.ha1, extension) : addAccount(e.name, e.password, extension);
    };
    for (const auto& e : entries) {
      if (e.hasExtension && !add(e, e.extension)) {
        SIP_LOG_ERROR("SipServer", "users: " + e.name + " does not fit (name, extension or room)");
        return false;
      }
    }
    for (const auto& e : entries) {
      if (!e.hasExtension && !add(e, String())) {
        SIP_LOG_ERROR("SipServer", "users: " + e.name + " does not fit (name or room)");
        return false;
      }
    }
    return true;
  }

  /// Loads the accounts from a JSON document held in a String.
  bool loadUsers(const String& json) { return loadUsers(json.c_str(), json.length()); }

  /// Writes the current registrations as
  /// {"bindings":[{"user":"bob","address":"10.0.0.5:5062","contact":"sip:...","expiresIn":3500}, ...]}
  /// expiresIn is the remaining lifetime in seconds. Returns false when the output failed.
  bool saveBindings(Print& out) const {
    PrintJsonSink sink(out);
    TinyJSON::Writer w(sink);
    const uint32_t now = millis();
    w.beginObject();
    w.beginArray("bindings");
    for (const auto& b : bindings) {
      if (!b.used || sipDue(now, b.expiresAt)) continue;
      String address = b.ip.toString() + ":" + String(b.port);
      w.beginObject();
      w.write("user", b.user.c_str());
      w.write("address", address.c_str());
      w.write("contact", b.contact.c_str());
      w.write("expiresIn", static_cast<long>(static_cast<int32_t>(b.expiresAt - now) / 1000));
      w.endObject();
    }
    w.endArray();
    w.endObject();
    return sink.isOk();
  }
  /// Writes the settings: the switches, the trunk, the extensions and the file of the recording, as
  /// {"authRequired":true,"selfRegistration":true,"trunkServer":"192.168.1.20:5060","trunkUser":"..",
  /// "trunkPassword":"..","trunkNumber":"+4930111","extensionLength":3,"receptionist":"alice",
  /// "recording":"/greeting.wav"} ("trunkServer" is "" without a trunk). The trunk password is
  /// written as plain text: the provider's digest challenge needs it. Returns false when the output
  /// failed.
  bool saveSettings(Print& out) const {
    PrintJsonSink sink(out);
    TinyJSON::Writer w(sink);
    w.beginObject();
    w.write("authRequired", authRequired);
    w.write("selfRegistration", selfRegistration);
    const String server = trunk.enabled ? trunk.ip.toString() + ":" + String(trunk.port) : String();
    w.write("trunkServer", server.c_str());
    w.write("trunkUser", trunk.user.c_str());
    w.write("trunkPassword", trunk.password.c_str());
    w.write("trunkNumber", trunkNumber.c_str());
    w.write("extensionLength", static_cast<long>(extensionLength));
    w.write("receptionist", receptionist.c_str());
    w.write("recording", recordingFile.c_str());
    w.endObject();
    return sink.isOk();
  }

  /// Reads a document written by saveSettings() (or an older one with the switches only). A value that
  /// is missing keeps its value. Returns false, and changes nothing, when the document is malformed or
  /// its trunk server is not an IP address with a port.
  bool loadSettings(const char* json, size_t length) {
    bool auth = authRequired;
    bool self = selfRegistration;
    bool hasServer = false;
    std::string server, user, password, number, recep, recording;
    bool hasUser = false, hasPassword = false, hasNumber = false, hasRecep = false, hasRecording = false;
    int32_t digits = static_cast<int32_t>(extensionLength);
    auto text = [](const TinyJSON::Value& v, std::string& out) {  // a string of any length
      std::string buf(v.decodedSize() + 1, '\0');
      if (!v.decode(&buf[0], buf.size()).ok()) return false;
      out.assign(buf.c_str());
      return true;
    };
    TinyJSON::Reader reader;
    auto onAuthRequired = [&](const TinyJSON::Value& v) { v.as(auth); };
    auto onSelfRegistration = [&](const TinyJSON::Value& v) { v.as(self); };
    auto onServer = [&](const TinyJSON::Value& v) { hasServer = text(v, server); };
    auto onUser = [&](const TinyJSON::Value& v) { hasUser = text(v, user); };
    auto onPassword = [&](const TinyJSON::Value& v) { hasPassword = text(v, password); };
    auto onNumber = [&](const TinyJSON::Value& v) { hasNumber = text(v, number); };
    auto onDigits = [&](const TinyJSON::Value& v) { v.as(digits); };
    auto onReceptionist = [&](const TinyJSON::Value& v) { hasRecep = text(v, recep); };
    auto onRecording = [&](const TinyJSON::Value& v) { hasRecording = text(v, recording); };
    reader.on("authRequired", onAuthRequired);
    reader.on("selfRegistration", onSelfRegistration);
    reader.on("trunkServer", onServer);
    reader.on("trunkUser", onUser);
    reader.on("trunkPassword", onPassword);
    reader.on("trunkNumber", onNumber);
    reader.on("extensionLength", onDigits);
    if (!reader.parse(json, length).ok()) return false;
    TinyJSON::Reader more;  // a reader takes TinyJSON_MAX_PATHS (8) paths: the rest in a second pass
    more.on("receptionist", onReceptionist);
    more.on("recording", onRecording);
    if (!more.parse(json, length).ok()) return false;
    IPAddress ip;
    uint16_t trunkPort = TINYSIP_DEFAULT_PORT;
    if (hasServer && !server.empty()) {
      const String text(server.c_str());
      const int colon = text.indexOf(':');
      if (colon >= 0) trunkPort = static_cast<uint16_t>(text.substring(colon + 1).toInt());
      if (!ip.fromString(colon < 0 ? text.c_str() : text.substring(0, colon).c_str()) || trunkPort == 0) return false;
    }
    authRequired = auth;
    selfRegistration = self;
    if (hasUser) trunk.user = user.c_str();
    if (hasPassword) trunk.password = password.c_str();
    if (hasServer) {
      trunk.enabled = !server.empty();
      if (trunk.enabled) {
        trunk.ip = ip;
        trunk.port = trunkPort;
      }
    }
    if (hasNumber) trunkNumber = number.c_str();
    if (digits >= 1 && digits <= 9) extensionLength = static_cast<size_t>(digits);
    if (hasRecep) receptionist = recep.c_str();
    if (hasRecording) recordingFile = recording.c_str();
    settingsVersion++;
    return true;
  }

  /// Counts the changes of the settings (saveSettings()): it goes up on each of them, so the sketch
  /// saves only when it has moved
  uint32_t settingsVersionNumber() const { return settingsVersion; }

  /// Advertises the server as "<instance>._sip._udp.local" (TinyMDNS) on mdnsUdp, so the clients find
  /// it on the network. Call after begin(); the domain must be an IP address. loop() answers the queries.
  /// The UDP object is used by the server from now on.
  template <typename U>
  bool advertise(U& mdnsUdp, const String& instance) {
    IPAddress address;
    if (!address.fromString(domain.c_str()) || instance.length() == 0) return false;
    if (mdns_) mdns_->end();
    mdns_.reset();
    mdns_.emplace(mdnsUdp, address);
    if (!mdns_->begin(instance.c_str()) || !mdns_->addService(instance.c_str(), "sip", "udp", port)) {
      mdns_.reset();
      return false;
    }
    return true;
  }

  /// Sets the callback called when a phone registers or leaves.
  void onRegistration(RegistrationCallback cb) { regCb = cb; }
  /// Sets the callback called for each routed request.
  void onRouted(RoutedCallback cb) { routedCb = cb; }

  /// Trunk: calls to numbers that are not registered here are sent to this server
  /// (a SIP provider or another PBX). user/password answer its digest challenge
  /// (INVITE 401/407); without them the challenge is passed on to the caller.
  void setTrunk(IPAddress ip, uint16_t trunkPort, const String& user, const String& password) {
    trunk.enabled = true;
    trunk.ip = ip;
    trunk.port = trunkPort;
    trunk.user = user;
    trunk.password = password;
    settingsVersion++;
  }

  /// Calls to unknown numbers are rejected again (404)
  void clearTrunk() {
    if (trunk.enabled) settingsVersion++;
    trunk.enabled = false;
  }

  /// True when a trunk to a provider is configured.
  bool hasTrunk() const { return trunk.enabled; }
  /// The address of the trunk.
  IPAddress trunkAddress() const { return trunk.ip; }
  /// The port of the trunk.
  uint16_t trunkPort() const { return trunk.port; }
  /// The account at the trunk (answers its digest challenge)
  const String& trunkUser() const { return trunk.user; }
  /// The password of the account at the trunk
  const String& trunkPassword() const { return trunk.password; }

  /// The number the provider delivers the trunk calls to (the trunk number), e.g. "+4930111".
  /// Digits after it are the extension of a user.
  void setTrunkNumber(const String& number) {
    if (trunkNumber != number) settingsVersion++;
    trunkNumber = number;
  }
  /// The trunk's own number: the number callers dial from outside.
  const String& trunkNumberOf() const { return trunkNumber; }

  /// Auto reply (needs arduino-audio-tools): a call from the trunk that selects no extension is
  /// answered by the server, which plays the recording (8 kHz, 16 bit mono PCM), asks for the
  /// extension by key presses and connects the call. Legs A and B are UDP sockets for the media.
  /// The recording array must stay valid. Returns false without arduino-audio-tools.
  bool setAutoAttendant(UDP& legA, uint16_t portA, UDP& legB, uint16_t portB, const int16_t* greeting,
                        size_t samples) {
#ifdef TINYSIP_HAS_AUDIOTOOLS
    ivrReady = ivr.begin(legA, portA, legB, portB);
    ivr.setGreeting(greeting, samples);
    return ivrReady;
#else
    (void)legA;
    (void)portA;
    (void)legB;
    (void)portB;
    (void)greeting;
    (void)samples;
    return false;
#endif
  }
  /// The stage of the auto reply call: 0 none, 1 greeting, 2 collecting the digits,
  /// 3 connecting the callee, 4 connected
  int autoReplyStage() const {
#ifdef TINYSIP_HAS_AUDIOTOOLS
    return ivrStage;
#else
    return 0;
#endif
  }
  /// The file the recording of the auto reply comes from ("": none): kept with the settings
  /// (saveSettings()), so that the screen (SipServerGUI) reads it again at the next start. The server
  /// itself plays what setAutoReplyRecording() gives it.
  void setAutoReplyRecordingFile(const String& path) {
    if (recordingFile != path) settingsVersion++;
    recordingFile = path;
  }
  /// The file of the recording of the auto reply ("": none)
  const String& autoReplyRecordingFile() const { return recordingFile; }

  /// The recording of the auto reply: 8 kHz, 16 bit mono PCM; nullptr: no message. The array must stay
  /// valid while calls use it. Takes effect for the next call.
  void setAutoReplyRecording(const int16_t* pcm, size_t samples) {
#ifdef TINYSIP_HAS_AUDIOTOOLS
    ivr.setGreeting(pcm, samples);
#else
    (void)pcm;
    (void)samples;
#endif
  }

  /// RTP packets relayed between the caller and the callee so far
  uint32_t autoReplyRelayed() const {
#ifdef TINYSIP_HAS_AUDIOTOOLS
    return ivr.packetsRelayed();
#else
    return 0;
#endif
  }
  /// True when the auto reply is set up.
  bool hasAutoAttendant() const {
#ifdef TINYSIP_HAS_AUDIOTOOLS
    return ivrReady;
#else
    return false;
#endif
  }

  /// Number of digits of an extension (default 3)
  /// Number of digits of an extension, 1 to 9 (default 3). Other values are set to the nearest.
  void setExtensionLength(size_t digits) {
    if (digits < 1 || digits > 9) {
      digits = digits < 1 ? 1 : 9;
      SIP_LOG_WARN("SipServer", "extension length must be 1 to 9 digits: using " + String(digits));
    }
    if (extensionLength != digits) settingsVersion++;
    extensionLength = digits;
  }
  /// The number of digits of an extension.
  size_t extensionLengthOf() const { return extensionLength; }

  /// The user who takes the calls that select no extension: 0 or 1, a wrong number of digits,
  /// an unknown extension, or a provider that delivers no extension at all.
  void setReceptionist(const String& user) {
    if (receptionist != user) settingsVersion++;
    receptionist = user;
  }
  /// The user that answers the calls from the trunk that have no extension.
  const String& receptionistOf() const { return receptionist; }

  /// Sets the extension of an account (digits only). Returns false if the user does not exist.
  bool setExtension(const String& user, const String& extension) {
    if (!isValidExtension(extension)) return false;
    if (findUserByExtension(extension) && !sameUser(findUserByExtension(extension)->name, user)) {
      SIP_LOG_ERROR("SipServer", "extension " + extension + " is already used");
      return false;
    }
    for (auto& u : users) {
      if (u.used && sameUser(u.name, user)) {
        if (u.extension != extension) {
          u.extension = extension;
          usersVersion++;  // the accounts file is saved again
          directoryChanged(millis());
        }
        return true;
      }
    }
    return false;
  }
  /// The extension of a user, empty when it has none.
  String extensionOf(const String& user) const {
    for (const auto& u : users) {
      if (u.used && sameUser(u.name, user)) return u.extension;
    }
    return String();
  }

  /// True when an account with this name exists.
  bool hasUser(const String& user) const { return findUser(user) != nullptr; }

  /// Number of current registrations
  size_t bindingCount() const {
    size_t c = 0;
    for (const auto& b : bindings) {
      if (b.used) c++;
    }
    return c;
  }

  /// Counts the changes of the registrations (a registration, an unregistration, an expiry) and of the
  /// accounts: it goes up on each of them, so the sketch saves only when it has moved
  uint32_t directoryVersionNumber() const { return directoryVersion; }

  /// Counts account-table changes (add, edit, remove).
  uint32_t userVersionNumber() const { return usersVersion; }

  /// The name of the account with the given index (0 .. userCount() - 1); empty when there is none
  String userNameAt(size_t index) const {
    size_t c = 0;
    for (const auto& u : users) {
      if (!u.used) continue;
      if (c++ == index) return u.name;
    }
    return String();
  }

  /// Number of accounts
  size_t userCount() const {
    size_t c = 0;
    for (const auto& u : users) {
      if (u.used) c++;
    }
    return c;
  }

  /// Number of active presence subscriptions
  size_t subscriptionCount() const {
    size_t c = 0;
    for (const auto& s : subscriptions) {
      if (s.used) c++;
    }
    return c;
  }

  /// Address (source of the REGISTER) of a registered user
  bool lookup(const String& user, IPAddress& ip, uint16_t& clientPort) const {
    const Binding* b = findBinding(user, millis());
    if (!b) return false;
    ip = b->ip;
    clientPort = b->port;
    return true;
  }

  /// Processes incoming packets and timers. Call it regularly from loop().
  void loop() {
    uint32_t now = millis();
    SipMessage msg;
    IPAddress ip;
    uint16_t p = 0;
    for (int i = 0; i < 16 && transport.receive(msg, ip, p); i++) {
      if (msg.isRequest) {
        onRequest(msg, ip, p, now);
      } else {
        onResponse(msg);
      }
    }
#ifdef TINYSIP_HAS_AUDIOTOOLS
    if (ivrStage != kIvrIdle) ivrTick(now);
#endif
    expireBindings(now);
    expireSubscriptions(now);
    retransmitForwardedRequests(now);
    retransmitStored(now);
    if (sipDue(now, nextExpiryMs_)) {  // once a minute
      nextExpiryMs_ = now + 60000UL;
      expireStoredMessages();
    }
    txs.expire(now);
    if (mdns_) mdns_->update();
  }

 private:
  /**
   * @brief The trunk to a provider.
   *
   * The trunk to a provider: its address, its account and whether it is in use.
   * Calls from the outside that carry the trunk's number are routed through it.
   */
  struct Trunk {
    bool enabled = false;
    IPAddress ip;
    uint16_t port = 5060;
    String user;
    String password;
  };

  /**
   * @brief A call forwarded to the trunk.
   *
   * A call forwarded to the trunk, kept until the call ends: what is needed to
   * answer the trunk's digest challenge, and to route the rest of the call
   * (CANCEL, ACK and BYE).
   */
  struct TrunkCall {
    bool used = false;
    String branch;      // branch of the last request sent to the trunk
    String callId;
    SipMessage invite;  // the INVITE as sent to the trunk
    String auth;        // credentials sent with the retried INVITE (reused by CANCEL)
    String authName;
    bool retried = false;
  };

  /**
   * @brief A registration in the location table.
   *
   * A registration, the server's location table entry: the user, the address
   * and contact it registered from, and when the registration expires.
   */
  struct Binding {
    bool used = false;
    String user;
    String contact;  // Contact URI as registered
    IPAddress ip;    // source of the REGISTER
    uint16_t port = 0;
    uint32_t expiresAt = 0;
  };

  /**
   * @brief An account of the server.
   *
   * An account of the server: the name, HA1 = MD5(name:realm:password) (the
   * password itself is not kept) and the extension.  The extension is digits
   * only, and empty when the account has none.
   */
  struct User {
    bool used = false;
    String name;
    String ha1;
    String extension;  // digits; empty when the account has none
  };

  // ------------------------------------------------------------ requests

  void onRequest(SipMessage& req, IPAddress ip, uint16_t p, uint32_t now) {
    SIP_LOG_DEBUG("SipServer", "<- " + req.method + " " + req.requestUri + " from " + ip.toString() + ":" + String(p));
    // A retransmission (same branch, method and sender) gets the answer the request has had, so it
    // is not handled a second time (a new 401 nonce, a second log line, a second forwarded BYE).
    // A forwarded request without an answer yet is forwarded again (forward() keeps its branch).
    if (req.method != "ACK") {
      SipTransaction* tx = txs.findRetransmission(req.topViaBranch(), req.method, ip, p);
      if (tx && tx->data.length()) {
        SIP_LOG_DEBUG("SipServer", "retransmitted " + req.method + ": last answer sent again");
        transport.send(ip, p, tx->data);
        return;
      }
      if (tx && tx->branch.length() == 0) return;  // answered here, nothing to send again
    }
    if (req.method == "CANCEL" && cancelForwarded(req, ip, p, now)) return;
    SipUri target;
    const bool local = req.method == "REGISTER" || req.method == "SUBSCRIBE" ||
                       (req.method == "OPTIONS" && target.parse(req.requestUri) && target.user.length() == 0);
    if (local) {
      handleLocally(req, ip, p, now);
      return;
    }
    if (!target.parse(req.requestUri)) {
      reply(req, 400, ip, p);
      return;
    }
    forward(req, ip, p, target.user, now);
  }

  /// A request the server answers itself (REGISTER, SUBSCRIBE, OPTIONS to the server). Its final
  /// answer is kept in a transaction (answer()), for the retransmissions of the request.
  void handleLocally(SipMessage& req, IPAddress ip, uint16_t p, uint32_t now) {
    answering_ = txs.create(SipTransaction::Server, now);
    if (answering_) {
      answering_->origBranch = req.topViaBranch();  // the branch stays empty: nothing is forwarded
      answering_->method = req.method;
      answering_->ip = ip;
      answering_->port = p;
    }
    SipUri target;
    if (req.method == "REGISTER") {
      handleRegister(req, ip, p, now);
    } else if (!target.parse(req.requestUri)) {
      reply(req, 400, ip, p);
    } else if (req.method == "SUBSCRIBE") {
      handleSubscribe(req, ip, p, target, now);
    } else {
      reply(req, 200, ip, p);  // OPTIONS: the server itself is alive (sipsak, monitoring)
    }
    if (answering_) answering_->completed = true;  // kept for the linger time only
    answering_ = nullptr;
  }

  /// Sends a response to a request of ip:p; the final answer of a request handled here is kept
  void answer(IPAddress ip, uint16_t p, const SipMessage& r) {
    const String wire = r.serialize();
    transport.send(ip, p, wire);
    if (answering_ && r.statusCode >= 200) answering_->data = wire;
  }

  /// True when user is registered from ip:p
  bool isRegisteredFrom(const String& user, IPAddress ip, uint16_t p, uint32_t now) const {
    const Binding* b = findBinding(user, now);
    return b && b->ip == ip && b->port == p;
  }

  /// A request from the trunk: the provider's address
  bool isFromTrunk(IPAddress ip, uint16_t p) const { return trunk.enabled && ip == trunk.ip && p == trunk.port; }

  const User* findUserByExtension(const String& extension) const {
    if (extension.length() == 0) return nullptr;
    for (const auto& u : users) {
      if (u.used && u.extension == extension) return &u;
    }
    return nullptr;
  }

  /// The local user a request for toUser goes to, or "" when there is none: a registered user
  /// name, an extension (dialed on the server's own phones, or in the number the provider
  /// delivers after the trunk number), or the receptionist for a provider call without a valid
  /// extension.
  String localTarget(const String& toUser, IPAddress ip, uint16_t p, uint32_t now) const {
    if (findBinding(toUser, now)) return toUser;
    if (const User* u = findUserByExtension(toUser)) return u->name;
    if (!isFromTrunk(ip, p) || trunkNumber.length() == 0) return String();
    String digits;
    if (toUser.startsWith(trunkNumber)) digits = toUser.substring(trunkNumber.length());
    if (const User* u = digits.length() == extensionLength ? findUserByExtension(digits) : nullptr) {
      return u->name;
    }
    return receptionist;  // "" when no receptionist is set: the call is rejected
  }

  void forward(SipMessage& req, IPAddress ip, uint16_t p, const String& toUser, uint32_t now) {
#ifdef TINYSIP_HAS_AUDIOTOOLS
    if (ivrStage != kIvrIdle && toUser == kIvrUser) {
      onAutoReplyRequest(req, ip, p, now);
      return;
    }
    if (req.method == "INVITE" && ivrReady && isFromTrunk(ip, p) && !isExtensionSelected(toUser)) {
      if (ivrStage == kIvrIdle) {
        startAutoReply(req, ip, p, now);
        return;
      }
      if (req.callId() == ivrCallId) return;  // a retransmitted INVITE of the auto reply
    }
#endif
    bool isAck = req.method == "ACK";
    const String local = localTarget(toUser, ip, p, now);
    const Binding* b = local.length() ? findBinding(local, now) : nullptr;
    if (!b && req.method == "MESSAGE" && (findUser(toUser) || findUserByExtension(toUser))) {
      // a user of this server that is not registered now: kept, and delivered when the user registers
      const User* u = findUser(toUser) ? findUser(toUser) : findUserByExtension(toUser);
      // the answer is kept: a retransmission of this MESSAGE gets it again and is not stored twice
      answering_ = txs.create(SipTransaction::Server, now);
      if (answering_) {
        answering_->origBranch = req.topViaBranch();
        answering_->method = req.method;
        answering_->ip = ip;
        answering_->port = p;
      }
      if (storeMessage(u->name, req, now)) {
        SIP_LOG_INFO("SipServer", "MESSAGE " + fromUserOf(req) + " -> " + u->name + ": not registered, stored (202)");
        reply(req, 202, ip, p);
      } else {
        SIP_LOG_WARN("SipServer", "MESSAGE for '" + u->name + "': not registered and the store is full, 480");
        reply(req, 480, ip, p);
      }
      if (answering_) answering_->completed = true;
      answering_ = nullptr;
      return;
    }
    if (!b && trunk.enabled && !isFromTrunk(ip, p)) {
      forwardToTrunk(req, ip, p, now);
      return;
    }
    if (!b) {
      SIP_LOG_WARN("SipServer", req.method + " for '" + toUser + "': no registered user, 404");
      if (!isAck) reply(req, 404, ip, p);
      return;
    }
    long hops = sipToLong(req.header("Max-Forwards"), 70);
    if (hops <= 0) {
      SIP_LOG_WARN("SipServer", "Max-Forwards exhausted, 483");
      if (!isAck) reply(req, 483, ip, p);
      return;
    }
    if (req.method == "REFER" && !isFromTrunk(ip, p) && !isRegisteredFrom(fromUserOf(req), ip, p, now)) {
      // a transfer moves a call: only a registered phone (from its own address) may ask for one
      SIP_LOG_WARN("SipServer", "REFER from " + ip.toString() + ":" + String(p) + " as '" + fromUserOf(req) +
                                    "': not registered there, 403");
      reply(req, 403, ip, p);
      return;
    }
    String clientBranch = req.topViaBranch();
    // a retransmission that has had no answer yet: sent again on the branch of the first copy
    SipTransaction* again = isAck ? nullptr : txs.findRetransmission(clientBranch, req.method, ip, p);
    if (again && req.method == "INVITE") return;  // the callee has it (the caller had the 100)
    String branch = again ? again->branch : sipRandomBranch();
    SipTransaction* tx = nullptr;
    if (!isAck && !again) {  // ACK is not a transaction of its own
      tx = txs.create(SipTransaction::Server, now);
      if (!tx) {
        reply(req, 503, ip, p);
        return;
      }
      tx->branch = branch;
      tx->origBranch = clientBranch;
      tx->method = req.method;
      tx->ip = ip;
      tx->port = p;
      if (req.method == "INVITE") {  // stops the client from retransmitting the INVITE
        tx->data = SipMessage::makeResponse(req, 100).serialize();
        transport.send(ip, p, tx->data);
      }
    }

    String fromUser = fromUserOf(req);
    Binding target = *b;  // copy: the table may change below
    req.setHeader("Max-Forwards", String(hops - 1));
    req.prependHeader("Via", "SIP/2.0/UDP " + domain + ":" + String(port) + ";branch=" + branch);
    req.requestUri = target.contact;
    transport.send(target.ip, target.port, req);
    // the caller has had the 100 and does not retransmit the INVITE: the server does, until the callee answers
    if (tx && req.method == "INVITE") retransmitForwarded(*tx, target.ip, target.port, req.serialize(), now);
    if (again) {
      SIP_LOG_DEBUG("SipServer", "retransmitted " + req.method + " " + fromUser + " -> " + local);
      return;
    }
    SIP_LOG_INFO("SipServer", req.method + " " + fromUser + " -> " + local);
    if (routedCb) routedCb(req.method, fromUser, local);
  }

  /// A response from a callee: pop our Via and send it to the origin of the request
  void onResponse(SipMessage& msg) {
    if (msg.cseqMethod() == "NOTIFY") return;  // answers to our NOTIFY: nothing to retry
#ifdef TINYSIP_HAS_AUDIOTOOLS
    if (ivrStage == kIvrConnecting && msg.callId() == ivrCalleeCallId && msg.cseqMethod() == "INVITE") {
      onAutoReplyCallee(msg, millis());
      return;
    }
    if (ivrCalleeCallId.length() && msg.callId() == ivrCalleeCallId) return;  // e.g. the 200 OK to our BYE
#endif
    const String branch = msg.topViaBranch();
    if (msg.cseqMethod() == "CANCEL") {
      // the answer to the CANCEL of Timer C (it has the branch of the INVITE): the caller does not see it
      SipTransaction* invite = txs.findServer(branch);
      if (invite && invite->method == "INVITE" && invite->cancelled) return;
    }
    if (msg.cseqMethod() == "MESSAGE" && onStoredMessageResponse(msg)) return;  // a stored message delivered
    if (msg.cseqMethod() == "INVITE" && answerTrunkChallenge(msg)) return;  // the caller does not see it
    if (msg.cseqMethod() == "INVITE" && msg.statusCode >= 200) freeTrunkCall(branch);
    SipTransaction* tx = txs.findServer(branch);
    if (!tx) {
      // the answer to a BYE the server sent itself (the end of an auto reply call) is expected
      if (msg.cseqMethod() != "BYE") SIP_LOG_WARN("SipServer", "response without a transaction dropped, branch " + branch);
      return;
    }
    msg.removeHeader("Via", 0);
    tx->data = msg.serialize();  // the answer for a retransmission of the request
    transport.send(tx->ip, tx->port, tx->data);
    // a final response ends the forwarded request: the entry is kept only for its retransmissions
    if (msg.statusCode >= 200) {
      tx->forwarded = String();
      tx->completed = true;
    } else if (tx->method == "INVITE" && !tx->completed && !tx->cancelled) {
      // ringing: the callee has it (no more retransmissions), and the call may be answered minutes
      // later. Timer C (restarted by each provisional response): then the callee gets a CANCEL.
      const uint32_t now = millis();
      tx->ringing = true;
      tx->giveUpAt = now + TINYSIP_INVITE_TIMEOUT_MS;
      tx->deadline = tx->giveUpAt + 2 * TINYSIP_TRANSACTION_TIMEOUT_MS;  // the CANCEL and the 408 after it
    } else if (tx->method != "INVITE") {
      tx->forwarded = String();
    }
  }

  /// Starts the retransmissions of a forwarded INVITE towards the callee (Timer A, from T1 doubling;
  /// Timer B: after 64*T1 without an answer the caller gets 408)
  void retransmitForwarded(SipTransaction& tx, IPAddress to, uint16_t toPort, const String& text, uint32_t now) {
    tx.forwarded = text;
    tx.forwardIp = to;
    tx.forwardPort = toPort;
    tx.interval = TINYSIP_T1_MS;
    tx.nextAt = now + TINYSIP_T1_MS;
    tx.giveUpAt = now + TINYSIP_TRANSACTION_TIMEOUT_MS;
    if ((int32_t)(tx.deadline - tx.giveUpAt) < 0) tx.deadline = tx.giveUpAt;  // freed after the 408, not before
  }

  /// Timer C of a forwarded INVITE that rings: the callee gets a CANCEL (with the branch of the INVITE,
  /// RFC 3261 16.8), and its 487 goes to the caller. Without an answer the caller gets 408 after 64*T1.
  void cancelRinging(SipTransaction& tx, uint32_t now) {
    SIP_LOG_WARN("SipServer", "INVITE not answered by " + tx.forwardIp.toString() + ":" + String(tx.forwardPort) +
                                  " in " + String(TINYSIP_INVITE_TIMEOUT_MS / 1000) + " s: CANCEL");
    sendCancel(tx, now);
  }

  /// The caller's CANCEL of an INVITE the server forwarded (RFC 3261 16.10): answered here with 200, and
  /// the callee gets a CANCEL of the server with the branch of the forwarded INVITE; its 487 goes to the
  /// caller. False when no INVITE of the caller is known (the CANCEL is routed as before).
  bool cancelForwarded(SipMessage& req, IPAddress ip, uint16_t p, uint32_t now) {
    SipTransaction* invite = txs.findRetransmission(req.topViaBranch(), "INVITE", ip, p);
    if (invite == nullptr || invite->branch.length() == 0) return false;
    reply(req, 200, ip, p);
    // an INVITE that was answered, or is cancelled already, is not cancelled again
    if (invite->completed || invite->cancelled || invite->forwarded.length() == 0) return true;
    SIP_LOG_INFO("SipServer", "CANCEL " + fromUserOf(req) + ": the callee is cancelled");
    sendCancel(*invite, now);
    return true;
  }

  /// A CANCEL of the server for the forwarded INVITE of tx (its branch); the INVITE is no longer sent
  /// again. Without an answer of the callee the caller gets 408 after 64*T1.
  void sendCancel(SipTransaction& tx, uint32_t now) {
    SipMessage invite;
    tx.cancelled = true;
    tx.giveUpAt = now + TINYSIP_TRANSACTION_TIMEOUT_MS;
    if ((int32_t)(tx.deadline - tx.giveUpAt) < 0) tx.deadline = tx.giveUpAt;
    if (!SipMessage::parse(tx.forwarded, invite)) return;
    SipMessage cancel = SipMessage::makeRequest("CANCEL", invite.requestUri);
    cancel.addHeader("Via", invite.header("Via"));  // our Via: the branch of the INVITE
    cancel.addHeader("Max-Forwards", "70");
    cancel.addHeader("From", invite.header("From"));
    cancel.addHeader("To", invite.header("To"));
    cancel.addHeader("Call-ID", invite.callId());
    cancel.addHeader("CSeq", String(invite.cseqNumber()) + " CANCEL");
    // the trunk had challenged the INVITE: the CANCEL carries the same credentials
    if (TrunkCall* call = findTrunkCallByBranch(tx.branch)) {
      if (call->auth.length()) cancel.addHeader(call->authName, call->auth);
    }
    transport.send(tx.forwardIp, tx.forwardPort, cancel);
  }

  /// Sends the forwarded INVITEs again that have no answer yet; the ones without an answer after
  /// 64*T1 end with 408 to the caller
  void retransmitForwardedRequests(uint32_t now) {
    for (auto& tx : txs.entries) {
      if (tx.role != SipTransaction::Server || tx.forwarded.length() == 0) continue;
      if (tx.ringing && !tx.cancelled) {
        if ((int32_t)(now - tx.giveUpAt) >= 0) cancelRinging(tx, now);  // Timer C
        continue;  // the callee has the INVITE: no retransmissions
      }
      if (tx.cancelled && (int32_t)(now - tx.giveUpAt) < 0) continue;  // waiting for the 487 of the callee
      if ((int32_t)(now - tx.giveUpAt) >= 0) {
        SIP_LOG_WARN("SipServer", tx.method + " not answered by " + tx.forwardIp.toString() + ":" +
                                      String(tx.forwardPort) + ", 408");
        SipMessage forwarded;
        if (SipMessage::parse(tx.forwarded, forwarded)) {
          forwarded.removeHeader("Via", 0);  // our Via: the response goes to the caller
          SipMessage timeout = SipMessage::makeResponse(forwarded, 408);
          if (timeout.header("To").indexOf("tag=") < 0) timeout.addToTag(sipRandomTag());
          tx.data = timeout.serialize();
          transport.send(tx.ip, tx.port, tx.data);
        }
        freeTrunkCall(tx.branch);
        tx.forwarded = String();
        tx.completed = true;
        continue;
      }
      if ((int32_t)(now - tx.nextAt) < 0) continue;
      SIP_LOG_DEBUG("SipServer", tx.method + " retransmitted to " + tx.forwardIp.toString() + ":" + String(tx.forwardPort));
      transport.send(tx.forwardIp, tx.forwardPort, tx.forwarded);
      tx.interval *= 2;  // INVITE: no T2 limit (RFC 3261 17.1.1.2)
      tx.nextAt = now + tx.interval;
    }
  }

#ifdef TINYSIP_HAS_AUDIOTOOLS
  // ----------------------------------------------------------- auto reply

  // the contact of the server in the calls of the auto reply
  static constexpr const char* kIvrUser = "tinysip-ivr";

  /// The user of a From or To header value
  static String userOfHeader(const String& value) {
    SipUri u;
    u.parse(SipUri::fromHeaderValue(value));
    return u.user;
  }

  /// A call from the trunk whose number selects no extension (a valid one: the trunk number plus
  /// the digits of a user)
  bool isExtensionSelected(const String& toUser) const {
    if (trunkNumber.length() == 0 || !toUser.startsWith(trunkNumber)) return false;
    String digits = toUser.substring(trunkNumber.length());
    return digits.length() == extensionLength && findUserByExtension(digits) != nullptr;
  }

  /// The caller's INVITE: 100 Trying, then 200 OK with the answer of the server (its media is
  /// SipIvr's leg A), and the recording starts
  void startAutoReply(SipMessage& req, IPAddress ip, uint16_t p, uint32_t now) {
    SipSdpInfo offer = SipSdp::parse(req.body);
    if (!offer.valid || offer.payloadType < 0) {
      reply(req, 488, ip, p);  // no G.711 audio in the offer
      return;
    }
    IPAddress media = ip;  // the RTP address of the caller: from its SDP, else its signalling address
    if (offer.address.length()) media.fromString(offer.address.c_str());

    reply(req, 100, ip, p);
    SipMessage ok = SipMessage::makeResponse(req, 200);
    ok.addToTag(sipRandomTag());
    ok.addHeader("Contact", "<sip:" + String(kIvrUser) + "@" + domain + ":" + String(port) + ">");
    ok.addHeader("Content-Type", "application/sdp");
    ok.body = SipSdp::answer(domain, ivr.portA(), offer.payloadType);
    transport.send(ip, p, ok);

    ivrTo = ok.header("To");
    ivrFrom = req.header("From");
    ivrCallId = req.callId();
    ivrCallerContact = req.contactUri();
    ivrCallerIp = ip;
    ivrCallerPort = p;
    ivrCSeq = 0;
    ivrDigits = "";
    ivrCalleeCallId = "";
    ivr.startCaller(media, offer.audioPort, offer.payloadType);
    ivr.playGreeting(now);
    ivrStage = kIvrGreeting;
    ivrStageAt = now;
    SIP_LOG_INFO("SipServer", "auto reply: call from " + userOfHeader(ivrFrom) + " without an extension");
  }

  /// Runs the auto reply: the media, the key presses and the timeouts
  void ivrTick(uint32_t now) {
    ivr.loop(now);
    if (ivrStage == kIvrGreeting && !ivr.isGreetingPlaying()) {
      ivrStage = kIvrCollect;
      ivrStageAt = now;
    }
    while (ivr.hasKey()) {
      const char key = ivr.takeKey();
      if (ivrStage != kIvrGreeting && ivrStage != kIvrCollect) break;  // the keys of a bridged call
      if (key == '#') {
        finishAutoReply(now);
        return;
      }
      if (key >= '0' && key <= '9' && ivrDigits.length() < 8) {
        ivrDigits += key;
        ivrStageAt = now;
        if (ivrDigits.length() == extensionLength) {
          finishAutoReply(now);
          return;
        }
      }
    }
    if (ivrStage == kIvrCollect && now - ivrStageAt > TINYSIP_IVR_TIMEOUT_MS) {
      finishAutoReply(now);
    } else if (ivrStage == kIvrConnecting && now - ivrStageAt > TINYSIP_IVR_CONNECT_MS) {
      SIP_LOG_WARN("SipServer", "auto reply: " + ivrCalleeUser + " did not answer, call ended");
      endAutoReply(true, true);
    }
  }

  /// The digits are complete: the user with the extension, or the receptionist
  void finishAutoReply(uint32_t now) {
    const User* u = ivrDigits.length() == extensionLength ? findUserByExtension(ivrDigits) : nullptr;
    String target = receptionist;
    if (u && findBinding(u->name, now)) target = u->name;
    if (target.length() == 0 || !findBinding(target, now)) {
      SIP_LOG_WARN("SipServer", "auto reply: no registered user for '" + ivrDigits + "', call ended");
      endAutoReply(true, false);
      return;
    }
    connectAutoReply(target, now);
  }

  /// The second leg: an INVITE to the registration of the user, with the media of leg B
  void connectAutoReply(const String& user, uint32_t now) {
    const Binding* b = findBinding(user, now);
    ivrCalleeUser = user;
    ivrCalleeIp = b->ip;
    ivrCalleePort = b->port;
    ivrCalleeContact = b->contact;
    ivrCalleeCallId = "ivr-" + sipRandomTag();
    ivrCalleeBranch = sipRandomBranch();
    ivrCalleeTo = "";

    SipMessage inv = SipMessage::makeRequest("INVITE", ivrCalleeContact);
    inv.prependHeader("Via", "SIP/2.0/UDP " + domain + ":" + String(port) + ";branch=" + ivrCalleeBranch);
    inv.addHeader("From", ivrFrom);
    inv.addHeader("To", "<sip:" + user + "@" + domain + ">");
    inv.addHeader("Call-ID", ivrCalleeCallId);
    inv.addHeader("CSeq", "1 INVITE");
    inv.addHeader("Contact", "<sip:" + String(kIvrUser) + "@" + domain + ":" + String(port) + ">");
    inv.addHeader("Content-Type", "application/sdp");
    inv.body = SipSdp::answer(domain, ivr.portB(), ivr.payloadType());
    transport.send(ivrCalleeIp, ivrCalleePort, inv);

    ivrStage = kIvrConnecting;
    ivrStageAt = now;
    SIP_LOG_INFO("SipServer", "auto reply: '" + ivrDigits + "' -> " + user);
    if (routedCb) routedCb("INVITE", userOfHeader(ivrFrom), user);
  }

  /// The answer of the callee: 200 OK is acknowledged and the audio is connected; a failure
  /// ends the call for the caller too
  void onAutoReplyCallee(SipMessage& msg, uint32_t now) {
    if (msg.statusCode < 200) return;  // ringing
    SipMessage ack = SipMessage::makeRequest("ACK", ivrCalleeContact);
    ack.addHeader("From", ivrFrom);
    ack.addHeader("To", msg.header("To"));
    ack.addHeader("Call-ID", ivrCalleeCallId);
    ack.addHeader("CSeq", "1 ACK");
    ack.prependHeader("Via", "SIP/2.0/UDP " + domain + ":" + String(port) + ";branch=" + ivrCalleeBranch);
    if (msg.statusCode != 200) {
      transport.send(ivrCalleeIp, ivrCalleePort, ack);  // a failure is acknowledged hop by hop
      SIP_LOG_WARN("SipServer", "auto reply: " + ivrCalleeUser + " answered " + String(msg.statusCode));
      endAutoReply(true, false);
      return;
    }
    if (msg.contactUri().length()) ivrCalleeContact = msg.contactUri();
    ack.requestUri = ivrCalleeContact;
    transport.send(ivrCalleeIp, ivrCalleePort, ack);
    ivrCalleeTo = msg.header("To");

    SipSdpInfo answer = SipSdp::parse(msg.body);
    if (!answer.valid || answer.audioPort == 0) {
      SIP_LOG_WARN("SipServer", "auto reply: " + ivrCalleeUser + " answered without audio, call ended");
      endAutoReply(true, true);
      return;
    }
    IPAddress media = ivrCalleeIp;
    if (answer.address.length()) media.fromString(answer.address.c_str());
    ivr.connectCallee(media, answer.audioPort);
    ivrStage = kIvrBridged;
    ivrStageAt = now;
    SIP_LOG_INFO("SipServer", "auto reply: connected to " + ivrCalleeUser);
  }

  /// Ends the call: BYE to the caller (tellCaller) and BYE or CANCEL to the callee (tellCallee)
  void endAutoReply(bool tellCaller, bool tellCallee) {
    if (ivrStage == kIvrIdle) return;
    ivr.stop();
    if (tellCaller) {
      SipMessage bye = SipMessage::makeRequest("BYE", ivrCallerContact);
      bye.addHeader("From", ivrTo);
      bye.addHeader("To", ivrFrom);
      bye.addHeader("Call-ID", ivrCallId);
      bye.addHeader("CSeq", String(++ivrCSeq) + " BYE");
      bye.prependHeader("Via", "SIP/2.0/UDP " + domain + ":" + String(port) + ";branch=" + sipRandomBranch());
      transport.send(ivrCallerIp, ivrCallerPort, bye);
    }
    if (tellCallee && ivrCalleeCallId.length()) {
      if (ivrStage == kIvrConnecting) {
        SipMessage cancel = SipMessage::makeRequest("CANCEL", ivrCalleeContact);
        cancel.addHeader("From", ivrFrom);
        cancel.addHeader("To", "<sip:" + ivrCalleeUser + "@" + domain + ">");
        cancel.addHeader("Call-ID", ivrCalleeCallId);
        cancel.addHeader("CSeq", "1 CANCEL");
        cancel.prependHeader("Via", "SIP/2.0/UDP " + domain + ":" + String(port) + ";branch=" + ivrCalleeBranch);
        transport.send(ivrCalleeIp, ivrCalleePort, cancel);
      } else {
        SipMessage bye = SipMessage::makeRequest("BYE", ivrCalleeContact);
        bye.addHeader("From", ivrFrom);
        bye.addHeader("To", ivrCalleeTo);
        bye.addHeader("Call-ID", ivrCalleeCallId);
        bye.addHeader("CSeq", "2 BYE");
        bye.prependHeader("Via", "SIP/2.0/UDP " + domain + ":" + String(port) + ";branch=" + sipRandomBranch());
        transport.send(ivrCalleeIp, ivrCalleePort, bye);
      }
    }
    SIP_LOG_INFO("SipServer", "auto reply: call ended");
    ivrStage = kIvrIdle;
    ivrCallId = "";
    ivrCalleeCallId = "";
  }

  /// Requests to the contact of the auto reply: from the caller or from the callee
  void onAutoReplyRequest(SipMessage& req, IPAddress ip, uint16_t p, uint32_t now) {
    (void)now;
    const String callId = req.callId();
    if (callId == ivrCallId) {  // the caller
      if (req.method == "BYE" || req.method == "CANCEL") {
        reply(req, 200, ip, p);
        SIP_LOG_INFO("SipServer", "auto reply: the caller hung up");
        endAutoReply(false, true);
      } else if (req.method != "ACK") {
        reply(req, 200, ip, p);
      }
      return;
    }
    if (ivrStage >= kIvrConnecting && callId == ivrCalleeCallId) {  // the callee
      if (req.method == "BYE") {
        reply(req, 200, ip, p);
        SIP_LOG_INFO("SipServer", "auto reply: " + ivrCalleeUser + " hung up");
        endAutoReply(true, false);
      } else if (req.method != "ACK") {
        reply(req, 200, ip, p);
      }
      return;
    }
    if (req.method != "ACK") reply(req, 481, ip, p);  // no such call
  }
#endif  // TINYSIP_HAS_AUDIOTOOLS

  // ----------------------------------------------------------- trunk

  /// A request for a number that is not registered here: sent to the trunk with our Via.
  /// An INVITE is remembered so it can be sent again with the credentials of the trunk.
  void forwardToTrunk(SipMessage& req, IPAddress ip, uint16_t p, uint32_t now) {
    const bool isInvite = req.method == "INVITE";
    const bool isAck = req.method == "ACK";
    long hops = sipToLong(req.header("Max-Forwards"), 70);
    if (hops <= 0) {
      SIP_LOG_WARN("SipServer", "Max-Forwards exhausted, 483");
      if (!isAck) reply(req, 483, ip, p);
      return;
    }
    const String clientBranch = req.topViaBranch();
    // a retransmission that has had no answer yet: sent again on the branch of the first copy
    SipTransaction* again = isAck ? nullptr : txs.findRetransmission(clientBranch, req.method, ip, p);
    if (again && isInvite) return;  // the trunk has it (the caller had the 100)
    if (isInvite) reply(req, 100, ip, p);  // stops the client from retransmitting the INVITE

    String branch;
    SipTransaction* tx = nullptr;
    if (isAck) {
      // ACK for a final response: hop by hop, same branch as the INVITE it acknowledges
      TrunkCall* call = findTrunkCallByCallId(req.callId());
      if (!call) return;
      branch = call->branch;
    } else if (again) {
      branch = again->branch;
    } else {
      branch = sipRandomBranch();
      tx = txs.create(SipTransaction::Server, now);
      if (!tx) {
        reply(req, 503, ip, p);
        return;
      }
      tx->branch = branch;
      tx->origBranch = clientBranch;
      tx->method = req.method;
      tx->ip = ip;
      tx->port = p;
      if (isInvite) tx->data = SipMessage::makeResponse(req, 100).serialize();
    }

    SipUri target;
    target.parse(req.requestUri);
    SipMessage out = req;
    out.setHeader("Max-Forwards", String(hops - 1));
    out.prependHeader("Via", "SIP/2.0/UDP " + domain + ":" + String(port) + ";branch=" + branch);
    out.requestUri = "sip:" + target.user + "@" + trunk.ip.toString() + ":" + String(trunk.port);
    if (!isInvite) {
      // CANCEL and the other requests of a challenged call carry its credentials
      TrunkCall* call = findTrunkCallByCallId(req.callId());
      if (call && call->auth.length()) out.setHeader(call->authName, call->auth);
    }
    if (isInvite) {
      TrunkCall* call = allocTrunkCall();
      call->branch = branch;
      call->callId = req.callId();
      call->invite = out;
      call->auth = "";
      call->authName = "";
      call->retried = false;
    }
    transport.send(trunk.ip, trunk.port, out);
    if (tx && isInvite) retransmitForwarded(*tx, trunk.ip, trunk.port, out.serialize(), now);
    if (!isAck && !again) {
      SIP_LOG_INFO("SipServer", req.method + " " + fromUserOf(req) + " -> trunk " + target.user);
      if (routedCb) routedCb(req.method, fromUserOf(req), target.user);
    }
  }

  /// A 401/407 to a forwarded INVITE: the trunk gets an ACK and the INVITE again, now with
  /// the digest credentials of the trunk. Returns false if the response is not handled here.
  bool answerTrunkChallenge(SipMessage& msg) {
    if (!trunk.enabled || trunk.password.length() == 0) return false;
    if (msg.statusCode != 401 && msg.statusCode != 407) return false;
    TrunkCall* call = findTrunkCallByBranch(msg.topViaBranch());
    if (!call || call->retried) return false;

    String value = msg.header("WWW-Authenticate");
    String authName = "Authorization";
    if (value.length() == 0) {
      value = msg.header("Proxy-Authenticate");
      authName = "Proxy-Authorization";
    }
    SipChallenge challenge;
    if (value.length() == 0 || !SipDigest::parseChallenge(value, challenge)) return false;

    const String oldBranch = call->branch;
    // ACK of the challenge (hop by hop, same branch as the INVITE)
    SipMessage ack = SipMessage::makeRequest("ACK", call->invite.requestUri);
    ack.addHeader("From", call->invite.header("From"));
    ack.addHeader("To", msg.header("To"));
    ack.addHeader("Call-ID", call->invite.callId());
    ack.addHeader("CSeq", String(call->invite.cseqNumber()) + " ACK");
    ack.prependHeader("Via", "SIP/2.0/UDP " + domain + ":" + String(port) + ";branch=" + oldBranch);
    transport.send(trunk.ip, trunk.port, ack);

    // the INVITE again: new branch, the same CSeq (the caller's dialog keeps its numbering)
    SipCredentials creds;
    creds.username = trunk.user;
    creds.password = trunk.password;
    const String auth = SipDigest::buildAuthorization(creds, challenge, "INVITE", call->invite.requestUri, 1,
                                                      sipRandomTag());
    const String newBranch = sipRandomBranch();
    SipMessage retry = call->invite;
    retry.removeHeader("Via", 0);
    retry.prependHeader("Via", "SIP/2.0/UDP " + domain + ":" + String(port) + ";branch=" + newBranch);
    retry.setHeader(authName, auth);
    call->branch = newBranch;
    call->auth = auth;
    call->authName = authName;
    call->retried = true;
    SipTransaction* tx = txs.findServer(oldBranch);  // the caller's answers follow the new branch
    if (tx) tx->branch = newBranch;
    transport.send(trunk.ip, trunk.port, retry);
    if (tx) retransmitForwarded(*tx, trunk.ip, trunk.port, retry.serialize(), millis());  // the new INVITE
    SIP_LOG_INFO("SipServer", "trunk challenge answered with the trunk account");
    return true;
  }

  TrunkCall* findTrunkCallByBranch(const String& branch) {
    for (auto& c : trunkCalls) {
      if (c.used && c.branch == branch) return &c;
    }
    return nullptr;
  }

  TrunkCall* findTrunkCallByCallId(const String& callId) {
    for (auto& c : trunkCalls) {
      if (c.used && c.callId == callId) return &c;
    }
    return nullptr;
  }

  /// A free entry, or the oldest one when the table is full
  TrunkCall* allocTrunkCall() {
    for (auto& c : trunkCalls) {
      if (!c.used) {
        c.used = true;
        return &c;
      }
    }
    TrunkCall& c = trunkCalls[trunkNext];
    trunkNext = (trunkNext + 1) % TINYSIP_MAX_TRUNK_CALLS;
    return &c;
  }

  void freeTrunkCall(const String& branch) {
    TrunkCall* c = findTrunkCallByBranch(branch);
    if (c) c->used = false;
  }

  void reply(const SipMessage& req, int code, IPAddress ip, uint16_t p) {
    answer(ip, p, SipMessage::makeResponse(req, code));
  }

  static String fromUserOf(const SipMessage& req) {
    SipUri u;
    u.parse(req.fromUri());
    return u.user;
  }

  // ---------------------------------------------------------- presence

  /**
   * @brief A presence subscription (watcher and target).
   *
   * A presence subscription: who watches whom (the watcher and the target), and
   * the dialog identifiers needed to send each NOTIFY.
   */
  struct Subscription {
    bool used = false;
    String callId;
    String watcherTag;   // From tag of the SUBSCRIBE: with callId it identifies the subscription
    String watcherFrom;  // From header value of the SUBSCRIBE: the To of each NOTIFY
    String contact;      // Contact of the watcher: the Request-URI of each NOTIFY
    String target;       // user whose presence is watched
    String tag;          // our tag of the dialog
    IPAddress ip;
    uint16_t port = 0;
    uint32_t cseq = 0;
    uint32_t expiresAt = 0;
    bool directory = false;  // Event: directory (the user list) instead of presence
  };

  // "presence;id=x" -> "presence"
  static String eventName(const String& value) {
    int semi = value.indexOf(';');
    String v = semi >= 0 ? value.substring(0, semi) : value;
    v.trim();
    return v;
  }

  void handleSubscribe(SipMessage& req, IPAddress ip, uint16_t p, const SipUri& target, uint32_t now) {
    String watcherTag = req.fromTag();
    if (target.user.length() == 0 || watcherTag.length() == 0 || req.callId().length() == 0) {
      reply(req, 400, ip, p);
      return;
    }
    const String event = eventName(req.header("Event"));
    const bool directory = event.equalsIgnoreCase("directory") && target.user == kDirectoryUser;
    if (!directory && !event.equalsIgnoreCase("presence")) {
      SIP_LOG_WARN("SipServer", "SUBSCRIBE for an unsupported event, 489");
      reply(req, 489, ip, p);
      return;
    }
    long expires = sipToLong(req.header("Expires"), TINYSIP_DEFAULT_EXPIRES);
    if (expires < 0) expires = TINYSIP_DEFAULT_EXPIRES;
    if (expires > 7200) expires = 7200;

    Subscription* s = findSubscription(req.callId(), watcherTag);
    if (expires == 0) {  // unsubscribe
      if (!s) {
        reply(req, 481, ip, p);  // no such subscription
        return;
      }
      SipMessage r = SipMessage::makeResponse(req, 200);
      r.addToTag(s->tag);
      answer(ip, p, r);
      sendNotify(*s, now, "deactivated");
      s->used = false;
      SIP_LOG_INFO("SipServer", "unsubscribed from " + s->target);
      return;
    }

    if (!s) {
      // a phone that started again subscribes with a new Call-ID: its old subscription to the same
      // target is replaced (it would keep a place until it expires, up to 2 hours)
      SipUri watcher;
      watcher.parse(req.fromUri());
      s = findSameWatcher(watcher.user, ip, p, target.user, directory);
      if (s) SIP_LOG_INFO("SipServer", "SUBSCRIBE of " + watcher.user + " replaces its earlier one to " + target.user);
    }
    if (!s) {
      s = allocSubscription();
      if (!s) {
        SIP_LOG_ERROR("SipServer", "no free subscription, 503");
        reply(req, 503, ip, p);
        return;
      }
      s->used = true;
    }
    if (s->callId != req.callId() || s->watcherTag != watcherTag) {  // a new dialog
      s->callId = req.callId();
      s->watcherTag = watcherTag;
      s->tag = sipRandomTag();
      s->cseq = 0;
    }
    s->watcherFrom = req.header("From");
    s->contact = req.contactUri();
    s->target = target.user;
    s->directory = directory;
    s->ip = ip;
    s->port = p;
    s->expiresAt = now + (uint32_t)expires * 1000UL;

    SipMessage r = SipMessage::makeResponse(req, 200);
    r.addToTag(s->tag);
    r.addHeader("Expires", String(expires));
    answer(ip, p, r);
    SIP_LOG_INFO("SipServer", "SUBSCRIBE " + target.user + " (" + event + ") expires=" + String(expires));
    sendNotify(*s, now);  // the current state at once
  }

  /// NOTIFY with the presence of s.target. endReason (e.g. "timeout") ends the subscription.
  void sendNotify(Subscription& s, uint32_t now, const char* endReason = nullptr) {
    String state;
    if (endReason) {
      state = String("terminated;reason=") + endReason;
    } else {
      long remaining = (int32_t)(s.expiresAt - now) / 1000;
      state = "active;expires=" + String(remaining > 0 ? remaining : 0);
    }
    SipMessage n = SipMessage::makeRequest("NOTIFY", s.contact);
    n.prependHeader("Via", "SIP/2.0/UDP " + domain + ":" + String(port) + ";branch=" + sipRandomBranch());
    n.addHeader("From", "<sip:" + s.target + "@" + domain + ">;tag=" + s.tag);
    n.addHeader("To", s.watcherFrom);
    n.addHeader("Call-ID", s.callId);
    n.addHeader("CSeq", String(s.cseq + 1) + " NOTIFY");
    n.addHeader("Contact", "<sip:" + s.target + "@" + domain + ":" + String(port) + ">");
    n.addHeader("Event", s.directory ? "directory" : "presence");
    n.addHeader("Subscription-State", state);
    if (s.directory) {
      n.addHeader("Content-Type", "application/json");
      n.body = directoryBody(now);
    } else {
      n.addHeader("Content-Type", "application/pidf+xml");
      n.body = pidfBody(s.target, now);
    }
    const String wire = n.serialize();
    if (s.directory && wire.length() > TINYSIP_MAX_MESSAGE_SIZE) {
      // a receiver drops a datagram above TINYSIP_MAX_MESSAGE_SIZE: say so here
      SIP_LOG_ERROR("SipServer", "directory of " + String(wire.length()) + " bytes does not fit in " +
                                     String(TINYSIP_MAX_MESSAGE_SIZE) + " bytes: not sent (see user-directory.md)");
      return;
    }
    s.cseq++;
    transport.send(s.ip, s.port, wire);
    SIP_LOG_DEBUG("SipServer", "NOTIFY " + s.target + " " + state);
  }

  /// PIDF document (RFC 3863) with the basic status: open when the user is registered
  String pidfBody(const String& user, uint32_t now) const {
    const char* basic = findBinding(user, now) ? "open" : "closed";
    return String("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n") +
           "<presence xmlns=\"urn:ietf:params:xml:ns:pidf\" entity=\"sip:" + user + "@" + domain + "\">\r\n" +
           "<tuple id=\"t\"><status><basic>" + basic + "</basic></status></tuple>\r\n</presence>\r\n";
  }

  void notifyPresence(const String& user, uint32_t now) {
    for (auto& s : subscriptions) {
      if (s.used && !s.directory && s.target == user && !sipDue(now, s.expiresAt)) sendNotify(s, now);
    }
  }

  /// The user directory (see SipDirectory.h): the document of the current state
  String directoryBody(uint32_t now) const {
    StringPrint out;
    PrintJsonSink sink(out);
    TinyJSON::Writer w(sink);
    w.beginObject();
    w.write("version", static_cast<unsigned long>(directoryVersion));
    w.beginArray("users");
    for (const auto& u : users) {
      if (!u.used) continue;
      w.beginObject();
      w.write("name", u.name.c_str());
      w.write("number", u.extension.c_str());
      w.write("online", findBinding(u.name, now) != nullptr);
      w.endObject();
    }
    w.endArray();
    w.endObject();
    return out.text;
  }

  /// The directory changed (an account, a number or a registration): its version goes up, and
  /// every directory subscriber gets the new document
  void directoryChanged(uint32_t now) {
    directoryVersion++;
    for (auto& s : subscriptions) {
      if (s.used && s.directory && !sipDue(now, s.expiresAt)) sendNotify(s, now);
    }
  }

  void expireSubscriptions(uint32_t now) {
    for (auto& s : subscriptions) {
      if (s.used && sipDue(now, s.expiresAt)) {
        sendNotify(s, now, "timeout");
        s.used = false;
      }
    }
  }

  Subscription* findSubscription(const String& callId, const String& watcherTag) {
    for (auto& s : subscriptions) {
      if (s.used && s.callId == callId && s.watcherTag == watcherTag) return &s;
    }
    return nullptr;
  }

  /// The subscription of the same phone (user, address and port) to the same target and event
  Subscription* findSameWatcher(const String& user, IPAddress ip, uint16_t p, const String& target, bool directory) {
    if (user.length() == 0) return nullptr;
    for (auto& s : subscriptions) {
      if (!s.used || s.ip != ip || s.port != p || s.directory != directory || s.target != target) continue;
      SipUri watcher;
      watcher.parse(SipUri::fromHeaderValue(s.watcherFrom));
      if (watcher.user.equalsIgnoreCase(user)) return &s;
    }
    return nullptr;
  }

  Subscription* allocSubscription() {
    for (auto& s : subscriptions) {
      if (!s.used) return &s;
    }
    return nullptr;
  }

  // ---------------------------------------------------------- REGISTER

  void handleRegister(SipMessage& req, IPAddress ip, uint16_t p, uint32_t now) {
    SipUri from;
    if (!from.parse(req.fromUri()) || from.user.length() == 0) {
      SIP_LOG_ERROR("SipServer", "REGISTER without a user name in From (" + req.header("From") + "), 400");
      reply(req, 400, ip, p);
      return;
    }
    String user = from.user;
    user.trim();

    if (authRequired) {
      String authValue = req.header("Authorization");
      SipAuthorization a;
      if (authValue.length() == 0 || !SipDigest::parseAuthorization(authValue, a) ||
          !isNonceValid(a.nonce, now)) {
        challenge(req, ip, p, now);
        return;
      }
      a.username.trim();
      a.realm.trim();
      // self-registration: an unknown user creates its account with the password it sends
      String newPassword = req.header("X-TinySIP-Password");
      newPassword.trim();
      if (selfRegistration && newPassword.length() && sameUser(a.username, user) && a.realm == realm &&
          !findUser(a.username)) {
        if (!addUser(a.username, newPassword)) {
          SIP_LOG_ERROR("SipServer", "no room for account " + a.username + ", 403");
          reply(req, 403, ip, p);
          return;
        }
        SIP_LOG_INFO("SipServer", "new account " + a.username);
      }

      const User* account = findUser(a.username);
      if (!account || !sameUser(a.username, user) || a.realm != realm) {
        SIP_LOG_WARN("SipServer", "REGISTER " + a.username + ": unknown user or realm, 403");
        SipMessage refused = SipMessage::makeResponse(req, 403);
        // an unknown user may create its account: the client sends its password only then (once),
        // not with every REGISTER
        if (selfRegistration && newPassword.length() == 0 && sameUser(a.username, user) && a.realm == realm) {
          refused.addHeader("X-TinySIP-Self-Registration", "on");
        }
        answer(ip, p, refused);
        return;
      }
      // HA1 was made with the account's spelling of the name: the client must use the same one
      String expected = SipDigest::responseFromHa1(account->ha1, "REGISTER", a.uri, a.nonce, a.qop, a.nc, a.cnonce);
      if (a.username != account->name || !expected.equalsIgnoreCase(a.response)) {
        SIP_LOG_WARN("SipServer", "REGISTER " + user + ": wrong digest response, 403");
        reply(req, 403, ip, p);
        return;
      }
    }

    String contactValue = req.header("Contact");
    String contactUri = SipUri::fromHeaderValue(contactValue);
    long expires = sipToLong(req.header("Expires"), TINYSIP_DEFAULT_EXPIRES);
    String ex;
    if (sipFindParam(contactValue, "expires", ex)) expires = sipToLong(ex, expires);
    if (expires < 0) expires = TINYSIP_DEFAULT_EXPIRES;
    if (expires > 7200) expires = 7200;

    SipMessage r = SipMessage::makeResponse(req, 200);
    if (contactValue == "*" || expires == 0) {
      if (removeBinding(user)) notifyRegistration(user, false, ip, p);
    } else {
      Binding* b = findOrAllocBinding(user);
      if (!b) {
        SIP_LOG_ERROR("SipServer", "no free binding for " + user + ", 503");
        reply(req, 503, ip, p);
        return;
      }
      bool fresh = !b->used || b->ip != ip || b->port != p;
      b->used = true;
      b->user = user;
      b->contact = contactUri;
      b->ip = ip;
      b->port = p;
      b->expiresAt = now + (uint32_t)expires * 1000UL;
      if (fresh) notifyRegistration(user, true, ip, p);
      deliverStored(user, now);  // the messages that came while the user was away
      r.addHeader("Contact", "<" + contactUri + ">;expires=" + String(expires));
      r.addHeader("Expires", String(expires));
    }
    answer(ip, p, r);
    SIP_LOG_INFO("SipServer", "REGISTER " + user + " expires=" + String(expires));
  }

  void challenge(const SipMessage& req, IPAddress ip, uint16_t p, uint32_t now) {
    SIP_LOG_DEBUG("SipServer", "REGISTER without valid credentials, challenged");
    SipMessage r = SipMessage::makeResponse(req, 401);
    r.addHeader("WWW-Authenticate", SipDigest::buildChallenge(realm, newNonce(now), true));
    answer(ip, p, r);
  }

  // Stateless nonce: 8 hex digits of the issue time followed by a keyed hash of them
  String nonceTail(const String& timeHex) const {
    return SipMD5::hexDigest(timeHex + ":" + secret).substring(0, 24);
  }

  String newNonce(uint32_t now) const {
    String t = sipHex(now, 8);
    return t + nonceTail(t);
  }

  bool isNonceValid(const String& nonce, uint32_t now) const {
    if (nonce.length() != 32) return false;
    String t = nonce.substring(0, 8);
    if (nonce.substring(8) != nonceTail(t)) return false;
    uint32_t issued = 0;
    for (size_t i = 0; i < 8; i++) {
      char c = t.charAt(i);
      uint8_t v = (c >= '0' && c <= '9') ? (uint8_t)(c - '0') : (uint8_t)((c | 0x20) - 'a' + 10);
      issued = (issued << 4) | v;
    }
    return (uint32_t)(now - issued) < (uint32_t)TINYSIP_NONCE_LIFETIME_MS;
  }

  // ------------------------------------------------------ stored messages

  /**
   * @brief The delivery of a stored message in progress.
   *
   * One per user at a time: the user's messages go out one after the other, in the order they came.
   * The text is only in the request; the message stays in the store until the phone takes it.
   */
  struct Delivery {
    bool used = false;
    uint32_t id = 0;  // of the message in the store
    String user;
    String branch;
    String request;   // the delivery as sent (retransmitted)
    IPAddress ip;     // where the delivery goes
    uint16_t port = 0;
    uint32_t nextAt = 0;
    uint32_t interval = 0;
    uint32_t giveUpAt = 0;
  };

  public:
  /// Where the text messages for users that are offline are kept: in RAM by default; a
  /// SipFileMessageStore keeps them in a JSON file, so they survive a restart and use almost no RAM.
  /// Set it before begin(); the store must live as long as the server.
  void setMessageStore(SipMessageStore& store) { messageStore = &store; }

  /// The number of text messages waiting for users that are not registered.
  size_t storedMessageCount() const { return messageStore->count(); }

  /// Drops the stored text messages older than TINYSIP_STORED_MESSAGE_MAX_AGE_S (called once a minute
  /// and before a delivery); returns how many. Nothing expires while the clock is not set (SipClock).
  size_t expireStoredMessages() {
    const uint32_t maxAge = static_cast<uint32_t>(TINYSIP_STORED_MESSAGE_MAX_AGE_S);
    const uint32_t now = SipClock::now();
    if (maxAge == 0 || now <= maxAge) return 0;
    const size_t n = messageStore->removeOlderThan(now - maxAge);
    if (n > 0) SIP_LOG_INFO("SipServer", String(static_cast<unsigned>(n)) + " stored message(s) expired");
    return n;
  }

  private:
  bool storeMessage(const String& user, const SipMessage& req, uint32_t now) {
    (void)now;
    return messageStore->add(user, req.header("From"), req.body);
  }

  void dropStored(const String& user) {
    for (auto& d : deliveries) {
      if (d.used && sameUser(d.user, user)) d = Delivery();
    }
    messageStore->removeUser(user);
  }

  // Sends user the first of its messages after id `after` (the next one goes when the phone took this
  // one). Nothing when a delivery to user is in progress, the user is not registered, or all the
  // delivery slots are busy (the message waits for the next registration).
  void deliverStored(const String& user, uint32_t now, uint32_t after = 0) {
    const Binding* b = findBinding(user, now);
    if (!b) return;
    Delivery* slot = nullptr;
    for (auto& d : deliveries) {
      if (d.used && sameUser(d.user, user)) return;  // one at a time
      if (!d.used && !slot) slot = &d;
    }
    if (!slot) return;
    if (after == 0) expireStoredMessages();  // an old message is not delivered
    SipStoredMessage m;
    if (!messageStore->next(user, after, m)) return;
    Delivery& d = *slot;
    d = Delivery();
    d.used = true;
    d.id = m.id;
    d.user = m.user;
    d.branch = sipRandomBranch();
    SipMessage req = SipMessage::makeRequest("MESSAGE", b->contact);
    req.addHeader("Via", "SIP/2.0/UDP " + domain + ":" + String(port) + ";branch=" + d.branch);
    req.addHeader("From", m.from);
    req.addHeader("To", "<sip:" + m.user + "@" + domain + ">");
    req.addHeader("Call-ID", sipRandomCallId());
    req.addHeader("CSeq", "1 MESSAGE");
    req.addHeader("Max-Forwards", "70");
    req.addHeader("Content-Type", "text/plain;charset=UTF-8");
    req.body = m.text;
    d.request = req.serialize();
    d.ip = b->ip;
    d.port = b->port;
    d.interval = TINYSIP_T1_MS;
    d.nextAt = now + TINYSIP_T1_MS;
    d.giveUpAt = now + TINYSIP_TRANSACTION_TIMEOUT_MS;
    transport.send(d.ip, d.port, d.request);
    SIP_LOG_INFO("SipServer", "stored MESSAGE delivered to " + d.user);
  }

  // The answer of a phone to a stored message: delivered, or refused for good, is the end of it (and
  // the next message of the user goes); a temporary failure keeps it for the next registration. False
  // when it is not for a stored message.
  bool onStoredMessageResponse(const SipMessage& msg) {
    const String branch = msg.topViaBranch();
    for (auto& d : deliveries) {
      if (!d.used || d.branch != branch) continue;
      if (msg.statusCode < 200) return true;
      const int code = msg.statusCode;
      const String user = d.user;
      const uint32_t id = d.id;
      d = Delivery();
      if (code == 408 || code == 480 || code == 486 || code == 503) {
        SIP_LOG_WARN("SipServer", "stored MESSAGE for " + user + ": " + String(code) + ", kept");
        return true;
      }
      if (code >= 300) SIP_LOG_WARN("SipServer", "stored MESSAGE for " + user + " refused: " + String(code));
      messageStore->remove(id);
      deliverStored(user, millis(), id);  // the next one
      return true;
    }
    return false;
  }

  // Sends the deliveries without an answer again (T1 doubling up to T2); after 64*T1 the message waits
  // for the next registration
  void retransmitStored(uint32_t now) {
    for (auto& d : deliveries) {
      if (!d.used) continue;
      if ((int32_t)(now - d.giveUpAt) >= 0) {
        SIP_LOG_WARN("SipServer", "stored MESSAGE for " + d.user + ": no answer, kept");
        d = Delivery();
        continue;
      }
      if ((int32_t)(now - d.nextAt) < 0) continue;
      transport.send(d.ip, d.port, d.request);
      d.interval = d.interval * 2 > (uint32_t)TINYSIP_T2_MS ? (uint32_t)TINYSIP_T2_MS : d.interval * 2;
      d.nextAt = now + d.interval;
    }
  }

  // ------------------------------------------------------ tables

  const User* findUser(const String& user) const {
    for (const auto& u : users) {
      if (u.used && sameUser(u.name, user)) return &u;
    }
    return nullptr;
  }

  const Binding* findBinding(const String& user, uint32_t now) const {
    if (user.length() == 0) return nullptr;
    for (const auto& b : bindings) {
      if (b.used && sameUser(b.user, user) && !sipDue(now, b.expiresAt)) return &b;
    }
    return nullptr;
  }

  Binding* findOrAllocBinding(const String& user) {
    Binding* freeSlot = nullptr;
    for (auto& b : bindings) {
      if (b.used && sameUser(b.user, user)) return &b;
      if (!b.used && !freeSlot) freeSlot = &b;
    }
    return freeSlot;
  }

  bool removeBinding(const String& user) {
    bool removed = false;
    for (auto& b : bindings) {
      if (b.used && sameUser(b.user, user)) {
        b.used = false;
        removed = true;
      }
    }
    return removed;
  }

  static bool sameUser(const String& a, const String& b) {
    String left = a;
    String right = b;
    left.trim();
    right.trim();
    return left.equalsIgnoreCase(right);
  }

  void expireBindings(uint32_t now) {
    for (auto& b : bindings) {
      if (b.used && sipDue(now, b.expiresAt)) {
        b.used = false;
        notifyRegistration(b.user, false, b.ip, b.port);
      }
    }
  }

  void notifyRegistration(const String& user, bool registered, IPAddress ip, uint16_t p) {
    SIP_LOG_INFO("SipServer", String(registered ? "registered " : "unregistered ") + user);
    notifyPresence(user, millis());
    directoryChanged(millis());
    if (regCb) regCb(user, registered, ip, p);
  }

  // ----------------------------------------------------------- members

#ifdef TINYSIP_HAS_AUDIOTOOLS
  // ---- auto reply (see startAutoReply): the caller's leg (ivrCall*) and the callee's leg (ivrCallee*)
  enum IvrStage : uint8_t { kIvrIdle, kIvrGreeting, kIvrCollect, kIvrConnecting, kIvrBridged };
  SipIvr ivr;
  bool ivrReady = false;
  IvrStage ivrStage = kIvrIdle;
  uint32_t ivrStageAt = 0;
  String ivrDigits;
  String ivrCallId, ivrFrom, ivrTo, ivrCallerContact;
  IPAddress ivrCallerIp;
  uint16_t ivrCallerPort = 0;
  uint32_t ivrCSeq = 0;
  String ivrCalleeUser, ivrCalleeCallId, ivrCalleeBranch, ivrCalleeContact, ivrCalleeTo;
  IPAddress ivrCalleeIp;
  uint16_t ivrCalleePort = 0;
#endif

  Trunk trunk;
  String trunkNumber;
  size_t extensionLength = 3;
  String recordingFile;          // setAutoReplyRecordingFile()
  uint32_t settingsVersion = 0;  // settingsVersionNumber()
  String receptionist;
  TrunkCall trunkCalls[TINYSIP_MAX_TRUNK_CALLS];
  size_t trunkNext = 0;

  SipTransport transport;
  SipTransactionTable txs;
  SipTransaction* answering_ = nullptr;  // the request handled here now (handleLocally): keeps its answer
  Binding bindings[TINYSIP_MAX_BINDINGS];
  User users[TINYSIP_MAX_USERS];
  Subscription subscriptions[TINYSIP_MAX_SUBSCRIPTIONS];
  uint32_t directoryVersion = 0;  // counts the changes of the user directory
  uint32_t usersVersion = 0;      // counts the changes of the accounts table
  uint16_t port = TINYSIP_DEFAULT_PORT;
  String domain;
  String realm = TINYSIP_REALM;  // the digest realm: the accounts' HA1 depend on it
  SipRamMessageStore ramMessages;                       // the default message store
  uint32_t nextExpiryMs_ = 0;  // when the stored messages are checked for their age again
  SipMessageStore* messageStore = &ramMessages;         // text messages for users that are not registered
  Delivery deliveries[TINYSIP_MAX_MESSAGE_DELIVERIES];  // the stored messages on their way
  String secret;
  bool authRequired = false;
  bool selfRegistration = true;
  RegistrationCallback regCb;
  RoutedCallback routedCb;
  std::optional<TinyMDNS> mdns_;  // created by advertise()
};

}  // namespace tinysip
