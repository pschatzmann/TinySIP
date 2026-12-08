#pragma once
// SipStorage: where the telephone and the server keep their files (the settings, the contacts and the
// text messages). The sketch picks the storage and assigns it:
//
//   SipSDMMCStorage storage;                       // the SD card on the SD_MMC pins (SipSDMMCStorage.h)
//   SipSDStorage storage(SS);                      // an SD card on SPI (SipSDStorage.h)
//   SipSMBStorage storage(wifiClient, "nas", "share", "user", "password");  // a Windows share (TinySMB)
//   SipFTPStorage<WiFiClient> storage(IPAddress(192,168,1,10), "user", "password");  // FTP (TinyFTP)
//   telephone.setStorage(storage);
//
// SipFSStorage wraps any file system with the API of the Arduino File (SD_MMC, SD, LittleFS on the
// ESP32, the directories of the emulator). A storage on the network (needsNetwork()) is used once the
// Wi-Fi is connected.

#include <stddef.h>
#include <stdint.h>
#include <Arduino.h>

#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

#include "TinySIP/SipLogger.h"

namespace tinysip {

/**
 * @brief An open file of a SipStorage: implemented for each kind of file (see SipFileOf)
 */
class SipFileImpl {
 public:
  /// Destructor
  virtual ~SipFileImpl() = default;
  /// The bytes that can be read
  virtual int available() = 0;
  /// Reads a byte: -1 at the end
  virtual int read() = 0;
  /// Reads up to len bytes: fewer at the end of the file
  virtual size_t read(uint8_t* data, size_t len) {
    size_t n = 0;
    for (int c; n < len && (c = read()) >= 0; n++) data[n] = static_cast<uint8_t>(c);
    return n;
  }
  /// The next byte without reading it: -1 at the end
  virtual int peek() = 0;
  /// Writes a byte
  virtual size_t write(uint8_t c) = 0;
  /// Writes len bytes: the bytes written
  virtual size_t write(const uint8_t* data, size_t len) = 0;
  /// Writes what is buffered
  virtual void flush() = 0;
  /// Closes the file
  virtual void close() = 0;
  /// The size of the file in bytes
  virtual size_t size() = 0;
  /// True while the file is open
  virtual bool isOpen() = 0;
};

/**
 * @brief SipFileImpl for a file of type F with the API of the Arduino File (fs::File, the File of SD and
 * SdFat, SMBFile, FTPFile...)
 */
template <typename F>
class SipFileOf : public SipFileImpl {
 public:
  /// Takes the open file
  explicit SipFileOf(F file) : file_(std::move(file)) {}
  /// Destructor
  ~SipFileOf() override { close(); }
  /// The bytes that can be read
  int available() override { return file_.available(); }
  /// Reads a byte: -1 at the end
  int read() override { return file_.read(); }
  /// Reads up to len bytes: fewer at the end of the file
  size_t read(uint8_t* data, size_t len) override { return file_.readBytes(reinterpret_cast<char*>(data), len); }
  /// The next byte without reading it: -1 at the end
  int peek() override { return file_.peek(); }
  /// Writes a byte
  size_t write(uint8_t c) override { return file_.write(c); }
  /// Writes len bytes: the bytes written
  size_t write(const uint8_t* data, size_t len) override { return file_.write(data, len); }
  /// Writes what is buffered
  void flush() override { file_.flush(); }
  /// Closes the file
  void close() override {
    if (!closed_) file_.close();
    closed_ = true;
  }
  /// The size of the file in bytes
  size_t size() override { return static_cast<size_t>(file_.size()); }
  /// True while the file is open
  bool isOpen() override { return !closed_ && static_cast<bool>(file_); }

 protected:
  F file_;
  bool closed_ = false;
};

/**
 * @brief A file of a SipStorage: a Stream. Copies refer to the same open file, which is closed with
 * close() or when the last copy is gone.
 */
class SipFile : public Stream {
 public:
  /// An empty file (not open)
  SipFile() = default;
  /// The file of impl
  explicit SipFile(std::shared_ptr<SipFileImpl> impl) : impl_(std::move(impl)) {}

  /// A SipFile of an open file of any kind: an empty one when the file is not open
  template <typename F>
  static SipFile of(F file) {
    if (!file) return SipFile();
    return SipFile(std::make_shared<SipFileOf<F>>(std::move(file)));
  }

  /// The bytes that can be read
  int available() override { return impl_ ? impl_->available() : 0; }
  /// Reads a byte: -1 at the end
  int read() override { return impl_ ? impl_->read() : -1; }
  /// Reads up to len bytes: fewer at the end of the file
  size_t read(uint8_t* data, size_t len) { return impl_ ? impl_->read(data, len) : 0; }
  /// Reads up to len bytes: fewer at the end of the file
  size_t readBytes(char* data, size_t len) { return read(reinterpret_cast<uint8_t*>(data), len); }
  /// The next byte without reading it: -1 at the end
  int peek() override { return impl_ ? impl_->peek() : -1; }
  /// Writes a byte
  size_t write(uint8_t c) override { return impl_ ? impl_->write(c) : 0; }
  /// Writes len bytes: the bytes written
  size_t write(const uint8_t* data, size_t len) override { return impl_ ? impl_->write(data, len) : 0; }
  using Print::write;
  /// Writes what is buffered
  void flush() override {
    if (impl_) impl_->flush();
  }
  /// Closes the file
  void close() {
    if (impl_) impl_->close();
  }
  /// The size of the file in bytes
  size_t size() { return impl_ ? impl_->size() : 0; }
  /// True while the file is open
  explicit operator bool() const { return impl_ && impl_->isOpen(); }

 protected:
  std::shared_ptr<SipFileImpl> impl_;
};

/**
 * @brief Where the files are kept: SipSDMMCStorage, SipSDStorage, SipSMBStorage, SipFTPStorage or any
 * file system with SipFSStorage. The paths start with "/".
 */
class SipStorage {
 public:
  /// Destructor
  virtual ~SipStorage() = default;

  /// Opens the storage (mounts the card, connects to the server). Called before the first access.
  virtual bool begin() = 0;
  /// Closes the storage
  virtual void end() {}
  /// True when the storage is on the network: it is used once the Wi-Fi is connected
  virtual bool needsNetwork() const { return false; }

  /// True when the file (or folder) exists
  virtual bool exists(const char* path) = 0;
  /// Opens a file: mode "r" (read) or "w" (write: a new, empty file)
  virtual SipFile open(const char* path, const char* mode = "r") = 0;
  /// Removes a file
  virtual bool remove(const char* path) = 0;
  /// Makes a folder (one level)
  virtual bool mkdir(const char* path) = 0;
  /// Renames a file (to must not exist): copies it when the storage has no rename
  virtual bool rename(const char* from, const char* to) { return copyRename(from, to); }

  /// Makes the folder and its parents (mkdir() makes one level)
  virtual bool makeDirs(const std::string& folder) {
    bool ok = true;
    for (size_t end = 1; end <= folder.size(); end++) {
      if (end < folder.size() && folder[end] != '/') continue;
      const std::string part = folder.substr(0, end);
      if (part == "/") continue;
      if (!exists(part.c_str())) ok = mkdir(part.c_str()) && ok;
    }
    return ok;
  }

  /// Reads a whole file into text; false when the file does not exist
  bool readFile(const char* path, std::string& text) {
    if (!exists(path)) return false;
    SipFile file = open(path, "r");
    if (!file) return false;
    text.clear();
    uint8_t buffer[256];
    for (size_t n; (n = file.read(buffer, sizeof(buffer))) > 0;) text.append(reinterpret_cast<char*>(buffer), n);
    file.close();
    return true;
  }

  /// Writes what save() prints to the file at path: its folder is made when it does not exist
  bool writeFile(const char* path, const std::function<void(Print&)>& save) {
    const std::string p(path);
    const size_t slash = p.rfind('/');
    if (slash != std::string::npos && slash > 0) makeDirs(p.substr(0, slash));
    SipFile file = open(path, "w");
    if (!file) {
      SIP_LOG_WARN("SipStorage", "cannot write " + String(path));
      return false;
    }
    save(file);
    file.close();
    return true;
  }

 protected:
  /// rename() for a storage without one: copies the file and removes the original
  bool copyRename(const char* from, const char* to) {
    SipFile in = open(from, "r");
    if (!in) return false;
    SipFile out = open(to, "w");
    if (!out) return false;
    uint8_t buffer[256];
    bool ok = true;
    for (size_t n; (n = in.read(buffer, sizeof(buffer))) > 0;) ok = out.write(buffer, n) == n && ok;
    in.close();
    out.close();
    return ok && remove(from);
  }
};

namespace detail {
template <typename T, typename = void>
struct HasRename : std::false_type {};
template <typename T>
struct HasRename<T, decltype(void(std::declval<T&>().rename("", "")))> : std::true_type {};
}  // namespace detail

/**
 * @brief SipStorage for a file system FS_T with the API of the Arduino FS: open(path, "r"/"w"),
 * exists(), remove(), mkdir() and (if it has it) rename(). begin() calls onBegin (e.g. to mount the
 * card): without one, the file system must be begun by the sketch.
 */
template <typename FS_T>
class SipFSStorage : public SipStorage {
 public:
  /// fs: the file system; onBegin: called by begin() (nullptr: the sketch begins fs)
  explicit SipFSStorage(FS_T& fs, std::function<bool()> onBegin = nullptr) : fs_(fs), onBegin_(std::move(onBegin)) {}

  /// Calls onBegin (e.g. to mount the card); true without one
  bool begin() override { return onBegin_ ? onBegin_() : true; }
  /// True when the file (or folder) exists
  bool exists(const char* path) override { return fs_.exists(path); }
  /// Opens a file: "r" to read, "w" to write a new one
  SipFile open(const char* path, const char* mode = "r") override { return SipFile::of(fs_.open(path, mode)); }
  /// Removes a file
  bool remove(const char* path) override { return fs_.remove(path); }
  /// Makes a folder (one level)
  bool mkdir(const char* path) override { return fs_.mkdir(path); }
  /// Renames a file (to must not exist)
  bool rename(const char* from, const char* to) override {
    return renameFS(from, to, detail::HasRename<FS_T>());
  }

  /// The file system
  FS_T& fs() { return fs_; }

 protected:
  FS_T& fs_;
  std::function<bool()> onBegin_;

  bool renameFS(const char* from, const char* to, std::true_type) { return fs_.rename(from, to); }
  bool renameFS(const char* from, const char* to, std::false_type) { return copyRename(from, to); }
};

}  // namespace tinysip
