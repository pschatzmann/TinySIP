#pragma once
// SipFTPStorage: the files on a FTP server with the client of TinyFTP
// (https://github.com/pschatzmann/TinyFTP).
//
//   SipFTPStorage<WiFiClient> storage(IPAddress(192, 168, 1, 10), "user", "password");
//   telephone.setStorage(storage);
//
// It is on the network: the telephone reads its files once the Wi-Fi is connected. ClientType is the
// Client of the command and data connections. exists() uses SIZE (files only), rename() RNFR and RNTO.

#include <TinyFTP.h>

#include <string>

#include "TinySIP/storage/SipStorage.h"

namespace tinysip {

/**
 * @brief SipStorage on a FTP server (TinyFTP's FTPClient)
 */
template <class ClientType>
class SipFTPStorage : public SipStorage {
 public:
  SipFTPStorage(IPAddress server, const char* user = "anonymous", const char* password = "",
                int port = FTP_COMMAND_PORT)
      : ftp_(port), server_(server), user_(user), password_(password) {}

  /// Defines the server: the connections are opened on demand
  bool begin() override {
    if (begun_) return true;
    begun_ = ftp_.begin(server_, user_.c_str(), password_.c_str());
    return begun_;
  }
  /// Closes the storage
  void end() override {
    ftp_.end();
    begun_ = false;
  }
  /// True: the storage is on the network (used once the Wi-Fi is connected)
  bool needsNetwork() const override { return true; }

  /// True when the path is a file (SIZE answers 213)
  bool exists(const char* path) override {
    tinyftp::FTPBasicAPI* api = ftp_.idleSession();
    return api != nullptr && api->objectType(path) == tinyftp::TypeFile;
  }

  /// Opens a file: "r" to read, "w" to write a new one
  SipFile open(const char* path, const char* mode = "r") override {
    const bool write = mode != nullptr && mode[0] == 'w';
    return SipFile::of(ftp_.open(path, write ? tinyftp::WRITE_MODE : tinyftp::READ_MODE));
  }

  /// Removes a file
  bool remove(const char* path) override {
    tinyftp::FTPBasicAPI* api = ftp_.idleSession();
    return api != nullptr && api->del(path);
  }

  /// Makes the directory: true when it is there afterwards ("550": it exists already)
  bool mkdir(const char* path) override {
    tinyftp::FTPBasicAPI* api = ftp_.idleSession();
    const char* ok[] = {"257", "550", nullptr};
    return api != nullptr && api->cmd("MKD", path, ok);
  }

  /// The directories are made with MKD: a directory that exists already is not an error
  bool makeDirs(const std::string& folder) override {
    bool ok = true;
    for (size_t end = 1; end <= folder.size(); end++) {
      if (end < folder.size() && folder[end] != '/') continue;
      ok = mkdir(folder.substr(0, end).c_str()) && ok;
    }
    return ok;
  }

  /// Renames a file (to must not exist)
  bool rename(const char* from, const char* to) override {
    tinyftp::FTPBasicAPI* api = ftp_.idleSession();
    return api != nullptr && api->cmd("RNFR", from, "350") && api->cmd("RNTO", to, "250");
  }

  /// The FTP client
  tinyftp::FTPClient<ClientType>& client() { return ftp_; }

 protected:
  tinyftp::FTPClient<ClientType> ftp_;
  IPAddress server_;
  std::string user_, password_;
  bool begun_ = false;
};

}  // namespace tinysip
