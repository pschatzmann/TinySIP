#pragma once
// SipServerFiles: keeps the data of a SipServer in the files of a SipStorage, so that a sketch does not
// read and write them itself. Four JSON files:
//   /server-settings.json       the switches: authRequired and selfRegistration (read at start)
//   /server-users.json          the accounts (the digest of each password, not the password), saved when
//                               they change (read at start; a file written with passwords is rewritten)
//   /server-registrations.json  the registrations, saved on each change (for reference: they are not
//                               restored, the clients register again)
//   /server-messages.json       the text messages kept for users that are offline (SipFileMessageStore),
//                               delivered when the user registers
//
//   SipServer server;
//   SipSDMMCStorage storage;              // where the files are kept (SipStorage.h)
//   SipServerFiles files(server, storage);
//   void setup() {
//     server.begin(udp, TINYSIP_DEFAULT_PORT, address);
//     files.begin(USERS_JSON, sizeof(USERS_JSON) - 1);  // the accounts of the first start
//   }
//   void loop() {
//     server.loop();
//     files.saveChanges();
//   }
// SipServerGUI uses it too.

#include <stddef.h>
#include <stdint.h>
#include <Arduino.h>

#include <functional>
#include <memory>
#include <string>

#include "TinySIP/SipLogger.h"
#include "TinySIP/server/SipMessageStore.h"
#include "TinySIP/server/SipServer.h"
#include "TinySIP/storage/SipStorage.h"

namespace tinysip {

/**
 * @brief The settings, the accounts, the registrations and the stored text messages of a SipServer in
 * the files of a SipStorage
 */
class SipServerFiles {
 public:
  static constexpr const char* SETTINGS_FILE = "/server-settings.json";
  static constexpr const char* USERS_FILE = "/server-users.json";
  static constexpr const char* REGISTRATIONS_FILE = "/server-registrations.json";
  static constexpr const char* MESSAGES_FILE = "/server-messages.json";

  /// The files of server: the storage is set with setStorage()
  explicit SipServerFiles(SipServer& server) : server_(server) {}
  /// The files of server in storage
  SipServerFiles(SipServer& server, SipStorage& storage) : server_(server), storage_(&storage) {}

  /// Where the files are kept: SipSDMMCStorage, SipSDStorage, SipSMBStorage, SipFTPStorage... There is
  /// no default: without a storage nothing is saved. Call before begin().
  void setStorage(SipStorage& storage) { storage_ = &storage; }

  /// Opens the storage and reads the settings and the accounts. Without a users file, the accounts come
  /// from defaultUsers (a JSON document, see SipServer::loadUsers) and that document is written. The
  /// stored text messages are given to the server. Call once, after the server began; a storage on
  /// the network needs the Wi-Fi. False when the storage is not available.
  bool begin(const char* defaultUsers = "{\"users\":[]}", size_t defaultLength = 0) {
    if (defaultUsers != nullptr && defaultLength == 0) defaultLength = strlen(defaultUsers);
    openStorage();
    loadSettings();
    String users;
    if (readFile(USERS_FILE, users)) {
      if (!server_.loadUsers(users)) {
        SIP_LOG_ERROR("SipServerFiles", "bad users file");
      } else if (users.indexOf("\"password\"") >= 0) {
        saveAccounts();  // a file written by hand (or by an older version): the passwords become digests
      }
    } else {
      if (!server_.loadUsers(defaultUsers, defaultLength)) SIP_LOG_ERROR("SipServerFiles", "bad user document");
      saveAccounts();
    }
    savedAuthRequired_ = server_.isAuthRequired();
    savedSelfRegistration_ = server_.isSelfRegistration();
    savedUserVersion_ = server_.userVersionNumber();
    savedRegistrationVersion_ = server_.directoryVersionNumber();
    // the text messages for users that are offline are kept in their file only (they survive a restart)
    if (storageOpen_) {
      messages_.reset(new SipFileMessageStore<SipStorage>(*storage_, MESSAGES_FILE));
      if (messages_->begin()) {
        server_.setMessageStore(*messages_);
      } else {
        messages_.reset();
      }
    }
    return storageOpen_;
  }

  /// Saves what changed since the last save: the switches when they change, the accounts when they
  /// change (also the ones of self-registration), and the registrations when one comes, leaves or
  /// expires. The stored text messages are written by their store each time they change. Call from
  /// loop().
  void saveChanges() {
    if (server_.isAuthRequired() != savedAuthRequired_ || server_.isSelfRegistration() != savedSelfRegistration_) {
      saveSettings();
    }
    if (server_.userVersionNumber() != savedUserVersion_) saveAccounts();
    if (server_.directoryVersionNumber() != savedRegistrationVersion_) saveRegistrations();
  }

  /// True when the storage is open
  bool isOpen() const { return storageOpen_; }

  /// Writes the settings file (the switches authRequired and selfRegistration)
  void saveSettings() {
    savedAuthRequired_ = server_.isAuthRequired();
    savedSelfRegistration_ = server_.isSelfRegistration();
    writeFile(SETTINGS_FILE, [this](Print& out) { server_.saveSettings(out); });
  }

  /// Writes the users file (the digests of the passwords, not the passwords)
  void saveAccounts() {
    savedUserVersion_ = server_.userVersionNumber();
    writeFile(USERS_FILE, [this](Print& out) { server_.saveUsers(out); });
  }

  /// Writes the registrations file (for reference: it is not read at start)
  void saveRegistrations() {
    savedRegistrationVersion_ = server_.directoryVersionNumber();
    writeFile(REGISTRATIONS_FILE, [this](Print& out) { server_.saveBindings(out); });
  }

 protected:
  SipServer& server_;
  SipStorage* storage_ = nullptr;
  bool storageOpen_ = false;
  bool savedAuthRequired_ = false;  // the values at the last save
  bool savedSelfRegistration_ = false;
  uint32_t savedUserVersion_ = 0;
  uint32_t savedRegistrationVersion_ = 0;
  std::unique_ptr<SipFileMessageStore<SipStorage>> messages_;  // the stored text messages

  void openStorage() {
    if (storageOpen_) return;
    if (storage_ == nullptr) {
      SIP_LOG_WARN("SipServerFiles", "no storage (setStorage()): the data is not saved");
      return;
    }
    storageOpen_ = storage_->begin();
    if (!storageOpen_) SIP_LOG_ERROR("SipServerFiles", "storage not available: the data is not saved");
  }

  // the whole file as text; false when it does not exist
  bool readFile(const char* path, String& text) {
    std::string content;
    if (!storageOpen_ || !storage_->readFile(path, content)) return false;
    text = content.c_str();
    return true;
  }

  bool writeFile(const char* path, const std::function<void(Print&)>& save) {
    return storageOpen_ && storage_->writeFile(path, save);
  }

  // the switches of the settings file: the values of the sketch stay when the file is missing (it is
  // written then) or malformed
  void loadSettings() {
    String text;
    if (!readFile(SETTINGS_FILE, text)) {
      saveSettings();
      return;
    }
    if (!server_.loadSettings(text.c_str(), text.length())) {
      SIP_LOG_ERROR("SipServerFiles", "settings file malformed: the defaults of the sketch are used");
    }
  }
};

}  // namespace tinysip
