#pragma once
// Where the server keeps the text messages for users that are offline (see docs/text-messages.md).
//
//   SipRamMessageStore        in RAM (the default of SipServer): lost at a restart
//   SipFileMessageStore<FS>   in a JSON file: survives a restart, and keeps only one message in RAM
//                             at a time (while it is read or delivered)
//
// The file is {"messages":[{"id":1,"user":"carol","from":"<sip:alice@tinysip>;tag=8f2c","time":1765180800,
// "text":"..."}]}. "time" is when the message came (seconds since 1970, SipClock; 0 when the clock was not
// set, and missing in older files): the server drops the messages older than
// TINYSIP_STORED_MESSAGE_MAX_AGE_S (removeOlderThan()).
// It is read as a stream, one message at a time; a change (a message added or removed) writes a new
// file next to it (path + ".tmp") and renames it, so the file is never half written.

#include <stddef.h>
#include <stdint.h>
#include <Arduino.h>
#include <TinyJSON.h>

#include <utility>
#include <vector>

#include "TinySIP/SipClock.h"
#include "TinySIP/SipConfig.h"
#include "TinySIP/SipDirectory.h"  // PrintJsonSink
#include "TinySIP/SipLogger.h"

namespace tinysip {

/// One stored text message
struct SipStoredMessage {
  uint32_t id = 0;  // given by the store: increases with each message
  String user;      // the account it is for
  String from;      // the sender's From header (with its tag), sent with the delivery
  uint32_t time = 0;  // when it came: seconds since 1970 (0: unknown, the clock was not set)
  String text;
};

/**
 * @brief The text messages the server keeps for users that are offline.
 *
 * Implemented in RAM (SipRamMessageStore) and in a JSON file (SipFileMessageStore). The server reads
 * the messages of a user one at a time with next(), in the order they came.
 */
class SipMessageStore {
 public:
  virtual ~SipMessageStore() = default;
  /// Keeps a message; false when the store is full or cannot be written
  virtual bool add(const String& user, const String& from, const String& text) = 0;
  /// The first message of user (case is ignored) with an id above after; false when there is none
  virtual bool next(const String& user, uint32_t after, SipStoredMessage& out) = 0;
  /// Removes one message (delivered, or refused for good)
  virtual bool remove(uint32_t id) = 0;
  /// Removes the messages of user (the account was deleted); returns how many
  virtual size_t removeUser(const String& user) = 0;
  /// Removes the messages that came before time (seconds since 1970); the ones without a time stay.
  /// Returns how many.
  virtual size_t removeOlderThan(uint32_t time) = 0;
  /// The number of messages kept
  virtual size_t count() const = 0;
};

/**
 * @brief The text messages in RAM: lost at a restart. The default of SipServer.
 */
class SipRamMessageStore : public SipMessageStore {
 public:
  explicit SipRamMessageStore(size_t maxMessages = TINYSIP_MAX_STORED_MESSAGES) : max_(maxMessages) {}

  bool add(const String& user, const String& from, const String& text) override {
    if (messages_.size() >= max_) return false;
    SipStoredMessage m;
    m.id = ++lastId_;
    m.user = user;
    m.from = from;
    m.time = SipClock::now();
    m.text = text;
    messages_.push_back(std::move(m));
    return true;
  }

  bool next(const String& user, uint32_t after, SipStoredMessage& out) override {
    for (const auto& m : messages_) {
      if (m.id > after && m.user.equalsIgnoreCase(user)) {
        out = m;
        return true;
      }
    }
    return false;
  }

  bool remove(uint32_t id) override {
    for (size_t i = 0; i < messages_.size(); i++) {
      if (messages_[i].id == id) {
        messages_.erase(messages_.begin() + static_cast<long>(i));
        return true;
      }
    }
    return false;
  }

  size_t removeUser(const String& user) override {
    size_t n = 0;
    for (size_t i = messages_.size(); i-- > 0;) {
      if (messages_[i].user.equalsIgnoreCase(user)) {
        messages_.erase(messages_.begin() + static_cast<long>(i));
        n++;
      }
    }
    return n;
  }

  size_t removeOlderThan(uint32_t time) override {
    size_t n = 0;
    for (size_t i = messages_.size(); i-- > 0;) {
      if (isOlder(messages_[i], time)) {
        messages_.erase(messages_.begin() + static_cast<long>(i));
        n++;
      }
    }
    return n;
  }

  size_t count() const override { return messages_.size(); }

  /// True when m came before time (a message without a time is never older)
  static bool isOlder(const SipStoredMessage& m, uint32_t time) { return m.time != 0 && m.time < time; }

 private:
  std::vector<SipStoredMessage> messages_;
  size_t max_;
  uint32_t lastId_ = 0;
};

/**
 * @brief The text messages in a JSON file: they survive a restart of the server.
 *
 * FS_T is the file system: SD_MMC, SD or LittleFS on the ESP32 (fs::FS), or the directory of the
 * Arduino emulator on the desktop. In RAM are only the count, the last id and, while the file is read,
 * one message. Call begin() once the file system is mounted.
 *
 * @code
 * SipFileMessageStore<fs::SDMMCFS> messages(SD_MMC, "/server-messages.json");
 * SD_MMC.begin();
 * messages.begin();
 * server.setMessageStore(messages);
 * @endcode
 */
template <typename FS_T>
class SipFileMessageStore : public SipMessageStore {
 public:
  SipFileMessageStore(FS_T& fs, const char* path = "/server-messages.json",
                      size_t maxMessages = TINYSIP_MAX_STORED_MESSAGES)
      : fs_(fs), path_(path), tmp_(String(path) + ".tmp"), max_(maxMessages) {}

  /// Reads the file: the number of messages and the last id. A file that is not valid JSON is kept as
  /// it is and nothing is added to it (add() is false, the senders get 480): false.
  bool begin() {
    // a change that was written but not renamed (the power went off in between)
    if (!fs_.exists(path_.c_str()) && fs_.exists(tmp_.c_str())) fs_.rename(tmp_.c_str(), path_.c_str());
    count_ = 0;
    lastId_ = 0;
    broken_ = scanFile([this](const SipStoredMessage& m) {
                count_++;
                if (m.id > lastId_) lastId_ = m.id;
                return true;
              }) == kMalformed;
    if (broken_) SIP_LOG_ERROR("SipMessageStore", path_ + ": not a messages file, no message is stored");
    return !broken_;
  }

  bool add(const String& user, const String& from, const String& text) override {
    if (broken_ || count_ >= max_) return false;
    SipStoredMessage m;
    m.id = lastId_ + 1;
    m.user = user;
    m.from = from;
    m.time = SipClock::now();
    m.text = text;
    if (!rewrite([](const SipStoredMessage&) { return true; }, &m)) return false;
    lastId_ = m.id;
    return true;
  }

  bool next(const String& user, uint32_t after, SipStoredMessage& out) override {
    bool found = false;
    scanFile([&](const SipStoredMessage& m) {
      if (m.id <= after || !m.user.equalsIgnoreCase(user)) return true;
      out = m;
      found = true;
      return false;  // the first one is enough
    });
    return found;
  }

  bool remove(uint32_t id) override {
    if (broken_) return false;
    const size_t before = count_;
    return rewrite([id](const SipStoredMessage& m) { return m.id != id; }, nullptr) && count_ < before;
  }

  size_t removeUser(const String& user) override {
    if (broken_) return 0;
    const size_t before = count_;
    if (!rewrite([&](const SipStoredMessage& m) { return !m.user.equalsIgnoreCase(user); }, nullptr)) return 0;
    return before - count_;
  }

  size_t removeOlderThan(uint32_t time) override {
    if (broken_) return 0;
    bool any = false;  // the file is written only when a message goes
    scanFile([&](const SipStoredMessage& m) {
      any = SipRamMessageStore::isOlder(m, time);
      return !any;
    });
    if (!any) return 0;
    const size_t before = count_;
    if (!rewrite([&](const SipStoredMessage& m) { return !SipRamMessageStore::isOlder(m, time); }, nullptr)) return 0;
    return before - count_;
  }

  size_t count() const override { return count_; }

  /// The path of the file
  const String& path() const { return path_; }

 private:
  using File_T = decltype(std::declval<FS_T&>().open("", "r"));
  static constexpr int kMalformed = 0;
  static constexpr int kDone = 1;
  static constexpr int kStopped = 2;

  FS_T& fs_;
  String path_;
  String tmp_;
  size_t max_;
  size_t count_ = 0;
  uint32_t lastId_ = 0;
  bool broken_ = false;

  // Calls onMessage(const SipStoredMessage&) for each message of the file, until it returns false.
  // A missing or empty file has no messages.
  template <typename F>
  int scanFile(F onMessage) {
    if (!fs_.exists(path_.c_str())) return kDone;
    File_T file = fs_.open(path_.c_str(), "r");
    if (!file) return kDone;
    const int result = file.available() ? scan(file, onMessage) : kDone;
    file.close();
    return result;
  }

  template <typename F>
  static int scan(File_T& file, F& onMessage) {
    SipStoredMessage m;
    bool ok = true;
    bool stopped = false;
    // the strings come in chunks: a text is longer than TinyJSON_MAX_VALUE_LENGTH
    auto append = [&](TinyJSON::StringView c, String& out) {
      for (size_t i = 0; i < c.size; i++) out += c.data[i];
      if (out.length() > TINYSIP_MAX_MESSAGE_SIZE) ok = false;
    };
    auto onUser = [&](TinyJSON::StringView c, bool) { append(c, m.user); };
    auto onFrom = [&](TinyJSON::StringView c, bool) { append(c, m.from); };
    auto onText = [&](TinyJSON::StringView c, bool) { append(c, m.text); };
    auto onId = [&](const TinyJSON::Value& v) {
      unsigned long id = 0;
      if (!v.as(id)) ok = false;
      m.id = static_cast<uint32_t>(id);
    };
    auto onTime = [&](const TinyJSON::Value& v) {
      unsigned long t = 0;
      if (!v.as(t)) ok = false;
      m.time = static_cast<uint32_t>(t);
    };
    auto onEntry = [&](const TinyJSON::Value& v) -> bool {
      if (v.type() == TinyJSON::Type::ObjectStart) return true;
      if (v.type() != TinyJSON::Type::ObjectEnd || m.id == 0 || m.user.length() == 0) {
        ok = false;
        return false;
      }
      if (!onMessage(m)) {
        stopped = true;
        return false;
      }
      m = SipStoredMessage();
      return ok;
    };
    TinyJSON::Reader reader;
    reader.on("messages[].id", onId);
    reader.onString("messages[].user", onUser);
    reader.onString("messages[].from", onFrom);
    reader.on("messages[].time", onTime);
    reader.onString("messages[].text", onText);
    reader.on("messages[]", onEntry);
    TinyJSON::StreamSource<File_T> source(file);
    const bool parsed = reader.parse(source).ok();
    if (stopped) return kStopped;
    return parsed && ok ? kDone : kMalformed;
  }

  static void write(TinyJSON::Writer& w, const SipStoredMessage& m) {
    w.beginObject();
    w.write("id", static_cast<unsigned long>(m.id));
    w.write("user", m.user.c_str());
    w.write("from", m.from.c_str());
    w.write("time", static_cast<unsigned long>(m.time));
    w.write("text", m.text.c_str());
    w.endObject();
  }

  // Writes the messages that keep() takes, and extra, to the temporary file, then puts it in place of
  // the file. The file stays as it was when anything fails.
  template <typename Keep>
  bool rewrite(Keep keep, const SipStoredMessage* extra) {
    File_T out = fs_.open(tmp_.c_str(), "w");
    if (!out) {
      SIP_LOG_ERROR("SipMessageStore", "cannot write " + tmp_);
      return false;
    }
    size_t n = 0;
    bool ok;
    {
      PrintJsonSink sink(out);
      TinyJSON::Writer w(sink);
      w.beginObject();
      w.beginArray("messages");
      const int scanned = scanFile([&](const SipStoredMessage& m) {
        if (keep(m)) {
          write(w, m);
          n++;
        }
        return true;
      });
      if (extra) {
        write(w, *extra);
        n++;
      }
      w.endArray();
      w.endObject();
      ok = scanned == kDone && sink.isOk();
    }
    out.close();
    if (!ok) {
      fs_.remove(tmp_.c_str());
      SIP_LOG_ERROR("SipMessageStore", "cannot write " + path_);
      return false;
    }
    fs_.remove(path_.c_str());
    if (!fs_.rename(tmp_.c_str(), path_.c_str())) {
      SIP_LOG_ERROR("SipMessageStore", "cannot rename " + tmp_);
      return false;
    }
    count_ = n;
    return true;
  }
};

}  // namespace tinysip
