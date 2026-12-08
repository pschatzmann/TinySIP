// The storages of the files (SipStorage): a directory (SD_MMC of the emulator), the SD library (without
// rename: the file is copied), a share of a TinySMB server and a TinyFTP server. The servers run in a
// thread and are reached through the in-memory network of the TinyFTP tests (LoopNetwork).

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <atomic>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "TestHarness.h"
#include "TinySIP.h"
#include "TinySIP/client/Telephone.h"
#include "TinySIP/storage/SipSDMMCStorage.h"
#include "TinySIP/storage/SipSDStorage.h"
#include "TinySIP/storage/SipSMBStorage.h"
#include "TinySIP/storage/SipFTPStorage.h"
#include "TinySIP/boards/SipBoard.h"
#include "AudioTools/CoreAudio/AnalogAudioStream.h"
#include "LoopNetwork.h"  // TinyFTP/tests

using namespace tinysip;

namespace {

audio_tools::AnalogAudioStream microphone;
audio_tools::AnalogAudioStream speaker;

std::string tempDir(const char* name) {
  std::string dir = std::string("/tmp/tinysip-") + name + "XXXXXX";
  CHECK(mkdtemp(&dir[0]) != nullptr);
  return dir;
}

std::string text(SipStorage& storage, const char* path) {
  std::string content;
  if (!storage.readFile(path, content)) return "<missing>";
  return content;
}

/// What every storage must do: files in folders that are made, read back, renamed, removed, and the
/// text messages of SipFileMessageHistory
void checkStorage(SipStorage& storage, const std::string& folder) {
  CHECK(storage.begin());
  const std::string a = folder + "/sub/a.json", b = folder + "/sub/b.json";
  CHECK(!storage.exists(a.c_str()));
  CHECK(storage.writeFile(a.c_str(), [](Print& out) { out.print("{\"x\":1}"); }));
  CHECK(storage.exists(a.c_str()));
  CHECK_STR(String(text(storage, a.c_str()).c_str()), String("{\"x\":1}"));
  // "w" replaces the content
  CHECK(storage.writeFile(a.c_str(), [](Print& out) { out.print("{}"); }));
  CHECK_STR(String(text(storage, a.c_str()).c_str()), String("{}"));
  CHECK(storage.rename(a.c_str(), b.c_str()));
  CHECK(!storage.exists(a.c_str()));
  CHECK_STR(String(text(storage, b.c_str()).c_str()), String("{}"));
  CHECK(storage.remove(b.c_str()));
  CHECK(!storage.exists(b.c_str()));
  CHECK_STR(String(text(storage, b.c_str()).c_str()), String("<missing>"));

  // the history of the text messages writes a new file and renames it
  const std::string messages = folder + "/sub/messages.json";
  {
    SipFileMessageHistory<SipStorage> history(storage, messages.c_str(), 30, 10);
    CHECK(history.begin());
    SipChatMessage m;
    m.peer = "bob";
    m.address = "bob@192.168.1.23:5062";
    m.text = "Lunch at 12?";
    CHECK(history.add(m) != 0);
  }
  SipFileMessageHistory<SipStorage> history(storage, messages.c_str(), 30, 10);
  CHECK(history.begin());
  std::vector<SipChatMessage> list;
  CHECK(history.forEach([&](const SipChatMessage& x) {
    list.push_back(x);
    return true;
  }));
  CHECK(list.size() == 1);
  if (list.size() == 1) CHECK(list[0].peer == "bob" && list[0].text == "Lunch at 12?");
}

/// A server of the tests, run in a thread until it is destroyed
class ServerThread {
 public:
  explicit ServerThread(std::function<void()> loop) : loop_(std::move(loop)) {
    thread_ = std::thread([this]() {
      while (running_) {
        loop_();
        delay(1);
      }
    });
  }
  ~ServerThread() {
    running_ = false;
    thread_.join();
  }

 private:
  std::function<void()> loop_;
  std::atomic<bool> running_{true};
  std::thread thread_;
};

/// The emulator's SD with the mode strings of fs::FS, for the FTP server
class ModeSdFat : public SdFat {
 public:
  using SdFat::open;
  File open(const char* path, const char* mode) {
    int flags = mode[0] == 'r' ? (int)std::ios::in
                : mode[0] == 'a' ? (int)(std::ios::out | std::ios::app)
                                 : (int)std::ios::out;
    return SdFat::open(path, flags);
  }
  bool rename(const char* from, const char* to) { return std::rename(from, to) == 0; }
};

}  // namespace

TEST_CASE(sdmmc_storage_keeps_the_files_in_folders) {
  const std::string dir = tempDir("sdmmc");
  setenv("SD_MMC_ROOT", dir.c_str(), 1);
  SipSDMMCStorage storage;
  checkStorage(storage, "/phone");
  CHECK(std::filesystem::is_directory(dir + "/phone/sub"));
  unsetenv("SD_MMC_ROOT");
  std::filesystem::remove_all(dir);
}

// The emulator's SD has no rename(): the file is copied and the original removed
TEST_CASE(sd_storage_without_rename_copies_the_file) {
  const std::string dir = tempDir("sd");
  SipSDStorage storage(-1);  // nothing to begin in the emulator
  checkStorage(storage, dir);  // the emulator's SD takes the paths of the computer
  std::filesystem::remove_all(dir);
}

TEST_CASE(smb_storage_keeps_the_files_on_a_share) {
  const std::string dir = tempDir("smb");
  smb::FileSystemPosix files(dir.c_str());
  LoopServer listener(4450);
  smb::SMBServer<LoopServer> server(listener);
  server.addShare("phone", files);
  server.addUser("user", "pwd");
  server.begin();
  ServerThread thread([&]() { server.loop(); });

  LoopClient connection;
  SipSMBStorage storage(connection, "127.0.0.1", "phone", "user", "pwd", "", 4450);
  CHECK(storage.needsNetwork());
  checkStorage(storage, "/phone");
  CHECK(std::filesystem::is_directory(dir + "/phone/sub"));
  storage.end();
  std::filesystem::remove_all(dir);
}

TEST_CASE(ftp_storage_keeps_the_files_on_a_server) {
  const std::string dir = tempDir("ftp");
  ModeSdFat files;
  tinyftp::FTPServer<LoopServer, ModeSdFat> server(2121, &files, 52000);
  server.addUser("user", "pwd");
  server.begin();
  ServerThread thread([&]() { server.doLoop(); });

  SipFTPStorage<LoopClient> storage(IPAddress(127, 0, 0, 1), "user", "pwd", 2121);
  CHECK(storage.needsNetwork());
  checkStorage(storage, dir);  // the server's storage takes the paths of the computer
  CHECK(std::filesystem::is_directory(dir + "/sub"));
  storage.end();
  std::filesystem::remove_all(dir);
}

TEST_CASE(telephone_saves_and_loads_its_settings_with_the_storage) {
  const std::string dir = tempDir("phone");
  SipSDStorage storage(-1);
  {
    Telephone phone(microphone, speaker);
    phone.setStorage(storage);
    phone.setStorageFolder((dir + "/phone").c_str());
    phone.begin();
    PhoneConfig cfg = phone.config();
    cfg.user = "alice";
    cfg.number = "301";
    phone.applyConfig(cfg);  // saves the settings (incomplete: the client does not start)
  }
  CHECK(std::filesystem::exists(dir + "/phone/config.json"));
  Telephone restarted(microphone, speaker);
  restarted.setStorage(storage);
  restarted.setStorageFolder((dir + "/phone").c_str());
  restarted.begin();
  CHECK(restarted.config().user == "alice");
  CHECK(restarted.config().number == "301");
  std::filesystem::remove_all(dir);
}

// Without a storage nothing is saved, and the telephone works
TEST_CASE(telephone_without_a_storage_keeps_the_settings_in_ram) {
  Telephone phone(microphone, speaker);
  phone.begin();
  CHECK(!phone.hasStorage());
  PhoneConfig cfg = phone.config();
  cfg.user = "alice";
  phone.applyConfig(cfg);
  CHECK(phone.config().user == "alice");
}

// A storage on the network is read once the Wi-Fi is connected
TEST_CASE(telephone_reads_a_network_storage_when_the_wifi_is_connected) {
  const std::string dir = tempDir("smbphone");
  smb::FileSystemPosix files(dir.c_str());
  LoopServer listener(4451);
  smb::SMBServer<LoopServer> server(listener);
  server.addShare("phone", files);
  server.setGuestAccess(true);
  server.begin();
  ServerThread thread([&]() { server.loop(); });

  LoopClient connection;
  SipSMBStorage storage(connection, "127.0.0.1", "phone", "", "", "", 4451);
  CHECK(storage.begin());
  CHECK(storage.writeFile("/tel/config.json", [](Print& out) { out.print("{\"user\":\"carol\",\"number\":\"302\"}"); }));
  storage.end();

  Telephone phone(microphone, speaker);
  phone.setStorage(storage);
  phone.setStorageFolder("/tel");
  phone.begin();
  CHECK(phone.config().user.empty());  // no Wi-Fi yet
  phone.setWifiConnected(true);  // incomplete settings: the client does not start
  CHECK(phone.config().user == "carol");
  CHECK(phone.config().number == "302");
  storage.end();
  std::filesystem::remove_all(dir);
}

// The server's data: the accounts of the first start are written, changes are saved, and a restarted
// server reads them back
TEST_CASE(server_files_keep_the_accounts_and_settings) {
  const std::string dir = tempDir("server");
  setenv("SD_MMC_ROOT", dir.c_str(), 1);
  SipSDMMCStorage storage;
  {
    SipServer server;
    SipServerFiles files(server, storage);
    const char users[] = "{\"users\":[{\"name\":\"alice\",\"password\":\"alice-secret\"}]}";
    CHECK(files.begin(users, sizeof(users) - 1));
    CHECK(server.hasUser("alice"));
    CHECK(std::filesystem::exists(dir + "/server-users.json"));
    CHECK(server.addUser("bob", "bob-secret"));
    server.setSelfRegistration(true);
    files.saveChanges();
  }
  std::string saved;
  CHECK(storage.readFile("/server-users.json", saved));
  CHECK(saved.find("bob") != std::string::npos);
  CHECK(saved.find("bob-secret") == std::string::npos);  // only the digest
  SipServer restarted;
  SipServerFiles files(restarted, storage);
  CHECK(files.begin());
  CHECK(restarted.hasUser("alice") && restarted.hasUser("bob"));
  CHECK(restarted.isSelfRegistration());
  unsetenv("SD_MMC_ROOT");
  std::filesystem::remove_all(dir);
}

// The trunk, the extensions and the file of the recording are saved when they change, and a restarted
// server reads them back
TEST_CASE(server_files_keep_the_trunk_and_the_recording) {
  const std::string dir = tempDir("trunk");
  setenv("SD_MMC_ROOT", dir.c_str(), 1);
  SipSDMMCStorage storage;
  {
    SipServer server;
    SipServerFiles files(server, storage);
    CHECK(files.begin());
    server.setTrunk(IPAddress(192, 168, 1, 20), 5070, "provider-user", "provider-secret");
    server.setTrunkNumber("0441234567");
    server.setExtensionLength(4);
    server.setReceptionist("alice");
    server.setAutoReplyRecordingFile("/recordings/welcome.wav");
    files.saveChanges();
  }
  SipServer restarted;
  SipServerFiles files(restarted, storage);
  CHECK(files.begin());
  CHECK(restarted.hasTrunk());
  CHECK(restarted.trunkAddress() == IPAddress(192, 168, 1, 20));
  CHECK(restarted.trunkPort() == 5070);
  CHECK(restarted.trunkUser() == "provider-user");
  CHECK(restarted.trunkPassword() == "provider-secret");
  CHECK(restarted.trunkNumberOf() == "0441234567");
  CHECK(restarted.extensionLengthOf() == 4);
  CHECK(restarted.receptionistOf() == "alice");
  CHECK(restarted.autoReplyRecordingFile() == "/recordings/welcome.wav");
  // the trunk is removed: saved again
  restarted.clearTrunk();
  files.saveChanges();
  SipServer third;
  SipServerFiles thirdFiles(third, storage);
  CHECK(thirdFiles.begin());
  CHECK(!third.hasTrunk());
  CHECK(third.extensionLengthOf() == 4);
  unsetenv("SD_MMC_ROOT");
  std::filesystem::remove_all(dir);
}

// A board sets the pins of the storage it has; it refuses one it does not have, and a storage on the
// network needs no pins
TEST_CASE(board_configures_the_storage_it_has) {
  struct MmcBoard : public SipBoard {
    SipSilentMicrophone audio;
    audio_tools::AudioStream& speaker() override { return audio; }
    audio_tools::AudioStream& microphone() override { return audio; }
    using SipBoard::configure;
    int calls = 0;
    bool configure(SipSDMMCStorage& storage) override {
      calls++;
      storage.setPins(38, 40, 39, 41, 48, 47);
      return true;
    }
  } board;
  const std::string dir = tempDir("board");
  setenv("SD_MMC_ROOT", dir.c_str(), 1);
  SipSDMMCStorage mmc;
  CHECK(board.configure(mmc));
  CHECK(board.calls == 1);
  CHECK(mmc.begin());  // the pins are applied before the card is mounted
  SipSDStorage sd(-1);
  CHECK(!board.configure(sd));  // no SD card on SPI
  LoopClient connection;
  SipSMBStorage smb(connection, "127.0.0.1", "share");
  CHECK(board.configure(smb));
  unsetenv("SD_MMC_ROOT");
  std::filesystem::remove_all(dir);
}
