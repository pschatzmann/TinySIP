#pragma once
// The text messages of a phone (the Messages page of TelephoneGUI): the ones that came in and the ones
// sent, of all conversations.
//
//   SipRamMessageHistory        in RAM: lost at a restart (used without storage, and by the tests)
//   SipFileMessageHistory<FS>   in a JSON file: survives a restart and needs RAM only for the message
//                               being read
//
// The file is {"messages":[{"id":1,"peer":"bob","address":"bob@192.168.1.23:5062","out":false,
// "code":0,"time":1765180800,"text":"..."}, ...]}, the oldest first. "code" is the answer of an
// outgoing message, and 1 for an incoming one that is unread. "time" is in seconds since 1970 (0 when
// the clock was not set: see SipMessageHistory::setClock()); older files have none. It is read as a stream, one message at a time; a
// change writes a new file next to it (path + ".tmp") and renames it, so the file is never half written.
// Both keep the last maxPerPeer messages of the last maxPeers conversations: the oldest message of a
// conversation, and the conversation with the oldest last message, make room for new ones.

#include <stddef.h>
#include <stdint.h>
#include <Arduino.h>
#include <TinyJSON.h>

#include <time.h>

#include <cctype>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "TinySIP/SipConfig.h"
#include "TinySIP/SipDirectory.h"  // PrintJsonSink
#include "TinySIP/SipLogger.h"

namespace tinysip {

/// One text message of the phone
struct SipChatMessage {
  uint32_t id = 0;       // given by the history: higher for a later message
  std::string peer;      // the other side's name: the conversation (case is ignored)
  std::string address;   // where it came from, or where it was sent
  bool outgoing = false;
  int code = 0;          // outgoing: 0 sending, -1 not sent, then the final answer (200, 202, 404 ...)
  uint32_t time = 0;     // when it came or was sent: seconds since 1970 (0: unknown, the clock was not set)
  bool unread = false;   // a message that came in and was not shown yet
  std::string text;
};

/**
 * @brief The text messages of a phone, by conversation.
 *
 * The messages are visited in the order they came (forEach()); add(), setCode() and removePeer() change
 * them. Implemented in RAM (SipRamMessageHistory) and in a JSON file (SipFileMessageHistory).
 */
class SipMessageHistory {
 public:
  /// Visits a message; false stops the visit
  using Visitor = std::function<bool(const SipChatMessage&)>;

  SipMessageHistory(size_t maxPerPeer, size_t maxPeers) : maxPerPeer_(maxPerPeer), maxPeers_(maxPeers) {}
  virtual ~SipMessageHistory() = default;

  /// Visits the messages, the oldest first, until visit returns false; false when they cannot be read
  virtual bool forEach(const Visitor& visit) = 0;

  /// The clock of the messages' times: seconds since 1970, 0 while not known. The default is time(),
  /// which is known once the sketch set it (e.g. configTime() with an NTP server on the ESP32).
  using Clock = uint32_t (*)();
  /// Sets the clock of the messages' times (nullptr: the default, time())
  static void setClock(Clock clock) { clockRef() = clock; }
  /// The time now: seconds since 1970, 0 while the clock is not set
  static uint32_t now() {
    if (clockRef() != nullptr) return clockRef()();
    const time_t t = ::time(nullptr);
    return t > kClockSet ? static_cast<uint32_t>(t) : 0;  // before 2020: the clock was not set
  }

  /// The unread messages of each conversation (by the other side's name)
  std::vector<std::pair<std::string, size_t>> unreadByPeer() {
    std::vector<std::pair<std::string, size_t>> out;
    forEach([&](const SipChatMessage& m) {
      if (!m.unread) return true;
      for (auto& u : out) {
        if (samePeer(u.first, m.peer)) {
          u.second++;
          return true;
        }
      }
      out.push_back({m.peer, 1});
      return true;
    });
    return out;
  }

  /// The messages of a conversation were shown: they are no longer unread (nothing is written when none
  /// was unread)
  bool markRead(const std::string& peer) {
    bool any = false;
    forEach([&](const SipChatMessage& m) {
      any = m.unread && samePeer(m.peer, peer);
      return !any;
    });
    if (!any) return true;
    return rewrite(
        [&](SipChatMessage& x) {
          if (samePeer(x.peer, peer)) x.unread = false;
          return true;
        },
        nullptr);
  }

  /// Adds a message (its id is given here, and its time when it has none); 0 when it cannot be kept. The oldest message of its
  /// conversation, or the conversation with the oldest last message, makes room when needed.
  uint32_t add(SipChatMessage m) {
    size_t ofPeer = 0;
    uint32_t oldestOfPeer = 0;
    std::vector<std::pair<std::string, uint32_t>> peers;  // each conversation and its last message
    forEach([&](const SipChatMessage& x) {
      if (samePeer(x.peer, m.peer)) {
        ofPeer++;
        if (oldestOfPeer == 0) oldestOfPeer = x.id;
      }
      bool known = false;
      for (auto& p : peers) {
        if (samePeer(p.first, x.peer)) {
          p.second = x.id;
          known = true;
        }
      }
      if (!known) peers.push_back({x.peer, x.id});
      return true;
    });
    const uint32_t dropId = ofPeer >= maxPerPeer_ ? oldestOfPeer : 0;
    std::string dropPeer;
    if (ofPeer == 0 && peers.size() >= maxPeers_ && !peers.empty()) {
      size_t oldest = 0;
      for (size_t i = 1; i < peers.size(); i++) {
        if (peers[i].second < peers[oldest].second) oldest = i;
      }
      dropPeer = peers[oldest].first;
    }
    m.id = lastId_ + 1;
    if (m.time == 0) m.time = now();
    const bool ok = rewrite(
        [&](SipChatMessage& x) { return x.id != dropId && !(dropPeer.size() && samePeer(x.peer, dropPeer)); }, &m);
    if (!ok) return 0;
    lastId_ = m.id;
    return m.id;
  }

  /// Sets the answer to an outgoing message; false when there is no such message
  bool setCode(uint32_t id, int code) {
    bool found = false;
    const bool ok = rewrite(
        [&](SipChatMessage& x) {
          if (x.id == id) {
            x.code = code;
            found = true;
          }
          return true;
        },
        nullptr);
    return ok && found;
  }

  /// Removes the messages of a conversation
  bool removePeer(const std::string& peer) {
    return rewrite([&](SipChatMessage& x) { return !samePeer(x.peer, peer); }, nullptr);
  }

  /// Names are compared without case
  static bool samePeer(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) {
      if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
  }

 protected:
  /// Changes a message (false removes it)
  using Editor = std::function<bool(SipChatMessage&)>;
  /// Applies edit to each message and appends extra (when given); false when it cannot be written
  virtual bool rewrite(const Editor& edit, const SipChatMessage* extra) = 0;

  size_t maxPerPeer_;
  size_t maxPeers_;
  uint32_t lastId_ = 0;

  static constexpr time_t kClockSet = 1577836800;  // 2020-01-01
  static Clock& clockRef() {
    static Clock clock = nullptr;
    return clock;
  }
};

/**
 * @brief The messages of the phone in RAM: lost at a restart.
 */
class SipRamMessageHistory : public SipMessageHistory {
 public:
  SipRamMessageHistory(size_t maxPerPeer, size_t maxPeers) : SipMessageHistory(maxPerPeer, maxPeers) {}

  bool forEach(const Visitor& visit) override {
    for (const auto& m : messages_) {
      if (!visit(m)) break;
    }
    return true;
  }

 protected:
  bool rewrite(const Editor& edit, const SipChatMessage* extra) override {
    std::vector<SipChatMessage> kept;
    kept.reserve(messages_.size() + 1);
    for (auto& m : messages_) {
      if (edit(m)) kept.push_back(std::move(m));
    }
    if (extra) kept.push_back(*extra);
    messages_.swap(kept);
    return true;
  }

 private:
  std::vector<SipChatMessage> messages_;
};

/**
 * @brief The messages of the phone in a JSON file: they survive a restart.
 *
 * FS_T is the file system (SD_MMC, SD or LittleFS on the ESP32, the directory of the emulator on the
 * desktop). In RAM are only the last id and, while the file is read, one message. Call begin() once
 * the file system is mounted.
 */
template <typename FS_T>
class SipFileMessageHistory : public SipMessageHistory {
 public:
  SipFileMessageHistory(FS_T& fs, const char* path, size_t maxPerPeer, size_t maxPeers)
      : SipMessageHistory(maxPerPeer, maxPeers), fs_(fs), path_(path), tmp_(String(path) + ".tmp") {}

  /// Reads the file: the last id. A message that was still sending when the phone stopped is marked as
  /// not sent. A file that is not valid JSON is kept as it is and nothing is added to it: false.
  bool begin() {
    if (!fs_.exists(path_.c_str()) && fs_.exists(tmp_.c_str())) fs_.rename(tmp_.c_str(), path_.c_str());
    lastId_ = 0;
    bool sending = false;
    broken_ = scanFile([&](const SipChatMessage& m) {
                if (m.id > lastId_) lastId_ = m.id;
                sending = sending || (m.outgoing && m.code == 0);
                return true;
              }) == kMalformed;
    if (broken_) {
      SIP_LOG_ERROR("SipMessageHistory", path_ + ": not a messages file, the messages are not kept");
      return false;
    }
    if (sending) {  // the answer cannot come any more
      rewrite(
          [](SipChatMessage& m) {
            if (m.outgoing && m.code == 0) m.code = -1;
            return true;
          },
          nullptr);
    }
    return true;
  }

  bool forEach(const Visitor& visit) override { return scanFile(visit) != kMalformed; }

  /// The path of the file
  const String& path() const { return path_; }

 protected:
  bool rewrite(const Editor& edit, const SipChatMessage* extra) override {
    if (broken_) return false;
    File_T out = fs_.open(tmp_.c_str(), "w");
    if (!out) {
      SIP_LOG_ERROR("SipMessageHistory", "cannot write " + tmp_);
      return false;
    }
    bool ok;
    {
      PrintJsonSink sink(out);
      TinyJSON::Writer w(sink);
      w.beginObject();
      w.beginArray("messages");
      const int scanned = scanFile([&](const SipChatMessage& m) {
        SipChatMessage copy = m;
        if (edit(copy)) write(w, copy);
        return true;
      });
      if (extra) write(w, *extra);
      w.endArray();
      w.endObject();
      ok = scanned == kDone && sink.isOk();
    }
    out.close();
    if (!ok) {
      fs_.remove(tmp_.c_str());
      SIP_LOG_ERROR("SipMessageHistory", "cannot write " + path_);
      return false;
    }
    fs_.remove(path_.c_str());
    if (!fs_.rename(tmp_.c_str(), path_.c_str())) {
      SIP_LOG_ERROR("SipMessageHistory", "cannot rename " + tmp_);
      return false;
    }
    return true;
  }

 private:
  using File_T = decltype(std::declval<FS_T&>().open("", "r"));
  static constexpr int kMalformed = 0;
  static constexpr int kDone = 1;
  static constexpr int kStopped = 2;
  static constexpr int kUnreadCode = 1;  // the "code" of an incoming message that is unread

  FS_T& fs_;
  String path_;
  String tmp_;
  bool broken_ = false;

  template <typename F>
  int scanFile(F&& visit) {
    if (!fs_.exists(path_.c_str())) return kDone;
    File_T file = fs_.open(path_.c_str(), "r");
    if (!file) return kDone;
    const int result = file.available() ? scan(file, visit) : kDone;
    file.close();
    return result;
  }

  template <typename F>
  static int scan(File_T& file, F& visit) {
    SipChatMessage m;
    bool ok = true;
    bool stopped = false;
    // the strings come in chunks: a text is longer than TinyJSON_MAX_VALUE_LENGTH
    auto append = [&](TinyJSON::StringView c, std::string& out) {
      out.append(c.data, c.size);
      if (out.size() > TINYSIP_MAX_MESSAGE_SIZE) ok = false;
    };
    auto onPeer = [&](TinyJSON::StringView c, bool) { append(c, m.peer); };
    auto onAddress = [&](TinyJSON::StringView c, bool) { append(c, m.address); };
    auto onText = [&](TinyJSON::StringView c, bool) { append(c, m.text); };
    auto onId = [&](const TinyJSON::Value& v) {
      unsigned long id = 0;
      if (!v.as(id)) ok = false;
      m.id = static_cast<uint32_t>(id);
    };
    auto onOut = [&](const TinyJSON::Value& v) {
      if (!v.as(m.outgoing)) ok = false;
    };
    auto onCode = [&](const TinyJSON::Value& v) {
      long code = 0;
      if (!v.as(code)) ok = false;
      m.code = static_cast<int>(code);
    };
    auto onTime = [&](const TinyJSON::Value& v) {
      unsigned long t = 0;
      if (!v.as(t)) ok = false;
      m.time = static_cast<uint32_t>(t);
    };
    auto onEntry = [&](const TinyJSON::Value& v) -> bool {
      if (v.type() == TinyJSON::Type::ObjectStart) return true;
      if (v.type() != TinyJSON::Type::ObjectEnd || m.id == 0 || m.peer.empty()) {
        ok = false;
        return false;
      }
      if (!m.outgoing) {  // an incoming message has no answer: its code is the unread mark
        m.unread = m.code == kUnreadCode;
        m.code = 0;
      }
      if (!visit(m)) {
        stopped = true;
        return false;
      }
      m = SipChatMessage();
      return ok;
    };
    TinyJSON::Reader reader;
    reader.on("messages[].id", onId);
    reader.onString("messages[].peer", onPeer);
    reader.onString("messages[].address", onAddress);
    reader.on("messages[].out", onOut);
    reader.on("messages[].code", onCode);
    reader.on("messages[].time", onTime);
    reader.onString("messages[].text", onText);
    reader.on("messages[]", onEntry);
    TinyJSON::StreamSource<File_T> source(file);
    const bool parsed = reader.parse(source).ok();
    if (stopped) return kStopped;
    return parsed && ok ? kDone : kMalformed;
  }

  static void write(TinyJSON::Writer& w, const SipChatMessage& m) {
    w.beginObject();
    w.write("id", static_cast<unsigned long>(m.id));
    w.write("peer", m.peer.c_str());
    w.write("address", m.address.c_str());
    w.write("out", m.outgoing);
    w.write("code", static_cast<long>(m.outgoing ? m.code : (m.unread ? kUnreadCode : 0)));
    w.write("time", static_cast<unsigned long>(m.time));
    w.write("text", m.text.c_str());
    w.endObject();
  }
};

}  // namespace tinysip
