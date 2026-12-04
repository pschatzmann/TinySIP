#pragma once
// The user directory. A phone subscribes to sip:directory@<domain> with Event: directory and
// Accept: application/json. The server answers with a NOTIFY whose body is this document, and
// sends a new one whenever the directory changes:
//
//   {"version":12,"users":[{"name":"alice","number":"101","online":true},
//                          {"name":"bob","number":"","online":false}]}
//
// number is the extension of the user (empty when it has none); online means registered now.
// The document is read and written with TinyJSON. Without TinyJSON the directory is not offered.

#include <stddef.h>
#include <Arduino.h>
#include <stdint.h>

#include <vector>

#include "TinySIP/SipConfig.h"

#if __has_include(<TinyJSON.h>)
#include <TinyJSON.h>
#define TINYSIP_HAS_JSON 1
#endif

namespace tinysip {

/// The address of the directory: sip:directory@<domain>
constexpr const char* kDirectoryUser = "directory";

/**
 * @brief One entry of the user directory.
 *
 * One entry of the user directory: the user name, the number the server
 * assigned to it, and whether it is online.  The directory document lists these
 * entries.
 */
struct DirectoryUser {
  String name;
  String number;        // the extension, empty if none
  bool online = false;  // registered at the server now
};

#if defined(TINYSIP_HAS_JSON)

/**
 * @brief TinyJSON sink that writes to a Print.
 *
 * A TinyJSON sink that writes the document to a Print (a file or a String), so
 * the document is written without building it in memory first.  isOk() reports
 * whether every write succeeded.
 */
class PrintJsonSink : public TinyJSON::Sink {
 public:
  /// Writes into out.
  explicit PrintJsonSink(Print& out) : out_(out) {}
  /// Writes length bytes of JSON text; records a failure.
  TinyJSON::Error write(const char* data, size_t length) override {
    if (out_.write(reinterpret_cast<const uint8_t*>(data), length) != length) {
      ok_ = false;
      return TinyJSON::Error::BufferTooSmall;
    }
    return TinyJSON::Error::None;
  }
  /// False when a write to the Print failed.
  bool isOk() const { return ok_; }

 private:
  Print& out_;
  bool ok_ = true;
};

/**
 * @brief Print that collects the bytes in a String.
 *
 * A Print that collects the bytes in a String (text).  Used to build a document
 * in memory, for example in tests.
 */
class StringPrint : public Print {
 public:
  /// Appends one byte.
  size_t write(uint8_t b) override {
    text += static_cast<char>(b);
    return 1;
  }
  /// Appends len bytes.
  size_t write(const uint8_t* data, size_t len) override {
    for (size_t i = 0; i < len; i++) text += static_cast<char>(data[i]);
    return len;
  }
  String text;
};

/**
 * @brief Reads a user directory document.
 *
 * Reads a user directory document.  The handlers below are attached to the
 * paths of the document: they collect the fields of each entry in pending and
 * add the entry to users when it ends. A malformed document sets ok to false.
 */
struct DirectoryReader {
  std::vector<DirectoryUser>* users;
  uint32_t* version;
  DirectoryUser pending;
  bool hasName = false;
  bool ok = true;

  /**
   * @brief Handler of the version field.
   *
   * Handler of the version field of the directory document: stores the number
   * in the reader.
   */
  struct OnVersion {
    DirectoryReader* r;
    /// Stores the version number of the document.
    void operator()(const TinyJSON::Value& v) {
      unsigned long value = 0;
      if (r->version && v.as(value)) *r->version = static_cast<uint32_t>(value);
    }
  };
  /**
   * @brief Handler of the name field of an entry.
   *
   * Handler of the name field of a user entry: stores it in the entry being
   * read.
   */
  struct OnName {
    DirectoryReader* r;
    /// Stores the name of the entry being read.
    void operator()(const TinyJSON::Value& v) {
      char buf[TINYSIP_JSON_TEXT_MAX];
      if (r->hasName || !v.decode(buf, sizeof(buf)).ok()) {
        r->ok = false;
        return;
      }
      r->pending.name = buf;
      r->hasName = true;
    }
  };
  /**
   * @brief Handler of the number field of an entry.
   *
   * Handler of the number field of a user entry: the number the server assigned
   * to the user.
   */
  struct OnNumber {
    DirectoryReader* r;
    /// Stores the number of the entry being read.
    void operator()(const TinyJSON::Value& v) {
      char buf[TINYSIP_JSON_TEXT_MAX];
      if (!v.decode(buf, sizeof(buf)).ok()) {
        r->ok = false;
        return;
      }
      r->pending.number = buf;
    }
  };
  /**
   * @brief Handler of the online field of an entry.
   *
   * Handler of the online field of a user entry: stores the flag in the entry
   * being read.
   */
  struct OnOnline {
    DirectoryReader* r;
    /// Stores the online flag of the entry being read.
    void operator()(const TinyJSON::Value& v) {
      bool online = false;
      if (!v.as(online)) {
        r->ok = false;
        return;
      }
      r->pending.online = online;
    }
  };
  /**
   * @brief Handler of one element of the users array.
   *
   * Handler of one element of the users array.  It runs at the end of each
   * element (at the start it does nothing) and adds the entry to the users when
   * the element is an object with a name.
   */
  struct OnEntry {
    DirectoryReader* r;
    /// Closes the entry being read and adds it to the list.
    void operator()(const TinyJSON::Value& v) {
      if (v.type() == TinyJSON::Type::ObjectStart) return;
      if (v.type() != TinyJSON::Type::ObjectEnd || !r->hasName) {
        r->ok = false;
        return;
      }
      r->users->push_back(r->pending);
      r->pending = DirectoryUser();
      r->hasName = false;
    }
  };
};


/// Reads a directory document. The entries are appended to users; version (optional) gets the
/// version of the document. Returns false if the JSON is malformed or an entry does not fit.
inline bool parseDirectory(const char* json, size_t length, std::vector<DirectoryUser>& users,
                           uint32_t* version = nullptr) {
  DirectoryReader r{&users, version, DirectoryUser()};
  DirectoryReader::OnVersion onVersion{&r};
  DirectoryReader::OnName onName{&r};
  DirectoryReader::OnNumber onNumber{&r};
  DirectoryReader::OnOnline onOnline{&r};
  DirectoryReader::OnEntry onEntry{&r};
  TinyJSON::Reader reader;
  reader.on("version", onVersion);
  reader.on("users[].name", onName);
  reader.on("users[].number", onNumber);
  reader.on("users[].online", onOnline);
  reader.on("users[]", onEntry);
  if (!reader.parse(json, length).ok()) return false;
  return r.ok && !r.hasName;
}

#endif  // TINYSIP_HAS_JSON

}  // namespace tinysip
