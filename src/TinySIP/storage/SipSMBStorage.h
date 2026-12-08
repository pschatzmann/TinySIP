#pragma once
// SipSMBStorage: the files on a Windows share (SMB2: Windows, macOS, Samba, a NAS or a TinySMB server)
// with the client of TinySMB (https://github.com/pschatzmann/TinySMB).
//
//   WiFiClient smbClient;
//   SipSMBStorage storage(smbClient, "192.168.1.10", "phone", "user", "password");  // \\host\share
//   telephone.setStorage(storage);
//
// It is on the network: the telephone reads its files once the Wi-Fi is connected. The client
// reconnects when the connection was lost.

#include <SMB.h>

#include <string>

#include "TinySIP/storage/SipStorage.h"

namespace tinysip {

/**
 * @brief SipStorage on a share of a SMB server (TinySMB's SMBClient)
 */
class SipSMBStorage : public SipStorage {
 public:
  /// client: the connection (e.g. a WiFiClient); host and share: \\host\share; an empty user logs in
  /// anonymously
  SipSMBStorage(Client& client, const char* host, const char* share, const char* user = "",
                const char* password = "", const char* domain = "", uint16_t port = SMB_DEFAULT_PORT)
      : smb_(client), host_(host), share_(share), user_(user), password_(password), domain_(domain), port_(port) {}

  /// Connects to the share (again when the connection was lost)
  bool begin() override {
    if (smb_.isConnected()) return true;
    const bool ok = smb_.begin(host_.c_str(), share_.c_str(), user_.c_str(), password_.c_str(), domain_.c_str(), port_);
    if (!ok) SIP_LOG_WARN("SipSMBStorage", "cannot connect to \\\\" + String(host_.c_str()) + "\\" + share_.c_str());
    return ok;
  }
  /// Closes the storage
  void end() override { smb_.end(); }
  /// True: the storage is on the network (used once the Wi-Fi is connected)
  bool needsNetwork() const override { return true; }

  /// True when the file (or folder) exists
  bool exists(const char* path) override { return smb_.exists(path); }
  /// Opens a file: "r" to read, "w" to write a new one
  SipFile open(const char* path, const char* mode = "r") override { return SipFile::of(smb_.open(path, mode)); }
  /// Removes a file
  bool remove(const char* path) override { return smb_.remove(path); }
  /// Makes a folder (one level)
  bool mkdir(const char* path) override { return smb_.mkdir(path); }
  /// Renames a file (to must not exist)
  bool rename(const char* from, const char* to) override { return smb_.rename(from, to, true); }

  /// The SMB client (e.g. for its timeouts)
  smb::SMBClient& client() { return smb_; }

 protected:
  smb::SMBClient smb_;
  std::string host_, share_, user_, password_, domain_;
  uint16_t port_;
};

}  // namespace tinysip
