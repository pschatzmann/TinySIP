#pragma once
// Phones on the local network, found with mDNS (TinyMDNS: the same library on the boards and on the desktop).
//
// Each phone advertises <name>._sipphone._udp.local on its SIP port, with the TXT entry number=<phone
// number>, and the address of <name>.local. It asks for the other phones every interval (2 s by default).
// The socket is used by a background task (audio_tools::Task, a FreeRTOS task on the boards and a
// std::thread on the desktop), so the sketch's loop() is not blocked.
//
// PhoneDiscovery keeps no list of its own. What it hears goes to callbacks, called from the task:
//   onHeard(phone)  a phone answered (name, number, address, port)
//   onTime(now)     once per pass of the task, so the owner can drop the phones not heard lately
//   onStop()        when the task ends, so the owner can drop the phones it heard
// The owner keeps the phones in its own list and guards that list with a LockGuard (see
// SipContacts.h). Needs arduino-audio-tools (the Task and Mutex classes).

#include <stddef.h>
#include <Arduino.h>
#include <stdint.h>
#include <TinyMDNS.h>

#include <algorithm>
#include <functional>
#include <optional>
#include <vector>

#include "TinySIP/SipConfig.h"
#include "TinySIP/SipLogger.h"

#if __has_include("AudioTools/Concurrency/Concurrency.h")
#define TINYSIP_HAS_PHONE_DISCOVERY 1
#include "AudioTools/Concurrency/Concurrency.h"
#endif

namespace tinysip {

constexpr const char* kPhoneServiceName = "sipphone";  // TinyMDNS: the service and the protocol
constexpr const char* kPhoneProto = "udp";
constexpr const char* kPhoneService = "_sipphone._udp.local";  // the full name of the service
// How often the phones are asked (setInterval), and how long a phone is kept after its last answer
constexpr uint32_t kDefaultIntervalMs = 2000;
constexpr uint32_t kMinIntervalMs = 500;
constexpr uint32_t kMaxIntervalMs = 3600000UL;  // one hour
constexpr uint32_t kMinExpireMs = 10000;        // a phone is kept at least this long
constexpr uint32_t kExpireIntervals = 5;        // ... and at least this many intervals

/**
 * @brief A phone that answered a discovery query.
 *
 * A phone that answered a discovery query: its name, its number, its address
 * and the SIP port it listens on.
 */
struct PhoneInfo {
  String name;
  String number;  // the phone number (extension), empty if the phone has none
  IPAddress address;
  uint16_t port = 0;
};

}  // namespace tinysip

#if defined(TINYSIP_HAS_PHONE_DISCOVERY)

namespace tinysip {

/**
 * @brief Finds the phones on the network (mDNS).
 *
 * Finds the other phones on the network in the background with mDNS, and
 * advertises this phone with its name and number.  The discovery runs as a
 * background task (audio_tools::Task) and reports each phone through onHeard().
 */
class PhoneDiscovery {
 public:
  using HeardCallback = std::function<void(const PhoneInfo& phone)>;
  using TimeCallback = std::function<void(uint32_t nowMs)>;
  using StopCallback = std::function<void()>;

  /// Callbacks, set before begin()
  void onHeard(HeardCallback cb) { heard_ = cb; }
  /// Sets the callback called with the time of each discovery step.
  void onTime(TimeCallback cb) { time_ = cb; }
  /// Sets the callback called when discovery stops.
  void onStop(StopCallback cb) { stop_ = cb; }

  /// Starts the socket and the background task. name is this phone's user name, number its phone
  /// number (may be empty), address and sipPort are where it listens. The UDP object is used only
  /// by the task from now on.
  template <typename U>
  bool begin(U& udp, const String& name, const String& number, IPAddress address, uint16_t sipPort) {
    if (running_ || name.length() == 0) return false;
    mdns_.emplace(udp, address);
    if (!mdns_->begin(name.c_str()) || !mdns_->addService(name.c_str(), kPhoneServiceName, kPhoneProto, sipPort)) {
      mdns_.reset();
      return false;
    }
    name_ = name;
    {
      audio_tools::LockGuard guard(mutex_);
      number_ = number;
      numberChanged_ = false;
    }
    mdns_->addServiceTxt(kPhoneServiceName, kPhoneProto, "number", number.c_str());
    lastQuery_ = 0;
    running_ = true;
    return task_.begin([this]() { step(); });
  }

  /// Sets the phone number sent with the answers (empty if none). Can be called while running.
  void setNumber(const String& number) {
    audio_tools::LockGuard guard(mutex_);
    number_ = number;
    numberChanged_ = true;
  }

  /// How often the phones are asked, in ms: from 500 ms to one hour, default 2 s. A shorter interval
  /// finds the phones sooner and costs more traffic (every phone answers every query). Can be changed
  /// while running; the next query follows the new interval.
  void setInterval(uint32_t ms) {
    if (ms < kMinIntervalMs || ms > kMaxIntervalMs) {
      const uint32_t limited = ms < kMinIntervalMs ? kMinIntervalMs : kMaxIntervalMs;
      SIP_LOG_WARN("PhoneDiscovery", "interval " + String(ms) + " ms is out of range, using " + String(limited) + " ms");
      ms = limited;
    }
    audio_tools::LockGuard guard(mutex_);
    interval_ = ms;
  }

  /// The time between two discovery queries, in milliseconds.
  uint32_t interval() const {
    audio_tools::LockGuard guard(mutex_);
    return interval_;
  }

  /// How long a phone stays in the list after its last answer: kExpireIntervals intervals, at least
  /// kMinExpireMs. The owner drops the phones not heard for this long (see onTime()).
  uint32_t expireMs() const {
    const uint32_t expire = interval() * kExpireIntervals;
    return expire < kMinExpireMs ? kMinExpireMs : expire;
  }

  /// Asks the phones now, instead of at the next pass. The answers arrive over the next passes.
  void browseNow() {
    audio_tools::LockGuard guard(mutex_);
    browseNow_ = true;
  }

  /// Stops the task and leaves the multicast group
  void end() {
    if (!running_) return;
    task_.end();
    running_ = false;
    if (mdns_) mdns_->end();
    mdns_.reset();
    if (stop_) stop_();
  }

  /// True while discovery runs.
  bool isRunning() const { return running_; }

 private:
  // One pass of the task: answer the queries of the others, ask the phones when due, tell the owner the time.
  // TinyMDNS is used only here (and in begin()/end() while the task is not running), so it needs no lock.
  void step() {
    if (!mdns_) return;
    const uint32_t now = millis();
    bool browse = false;
    bool numberNew = false;
    uint32_t interval = kDefaultIntervalMs;
    String number;
    {
      audio_tools::LockGuard guard(mutex_);
      browse = browseNow_;
      browseNow_ = false;
      interval = interval_;
      numberNew = numberChanged_;
      numberChanged_ = false;
      if (numberNew) number = number_;
    }
    if (numberNew) mdns_->addServiceTxt(kPhoneServiceName, kPhoneProto, "number", number.c_str());
    mdns_->update();  // answers the queries of the others, sends our announcements, keeps the answers
    if (browse || lastQuery_ == 0 || now - lastQuery_ >= interval) {
      // a new round: the answers of the last one are dropped (a phone that is gone is no longer
      // reported), the others answer the query within a few ms
      lastQuery_ = now;
      mdns_->stopQueryService();
      reported_.clear();
      mdns_->startQueryService(kPhoneServiceName, kPhoneProto);
    }
    reportPhones();
    if (time_) time_(millis());
    delay(5);
  }

  // Reports each phone once per round, as soon as its answer is complete: the answers to our query
  // and the announcements of a phone that has just started (so it is listed at once, not one
  // interval later). Does not wait.
  void reportPhones() {
    const int found = mdns_->pollQueryService(0);
    const String suffix = String(".") + kPhoneService;
    for (int i = 0; i < found; i++) {
      // "bob._sipphone._udp.local" -> "bob"
      const String instance = mdns_->instanceName(i);
      if (!instance.endsWith(suffix)) continue;
      const String name = instance.substring(0, instance.length() - suffix.length());
      if (name.length() == 0 || name == name_) continue;  // our own answer
      const IPAddress address = mdns_->IP(i);
      if (static_cast<uint32_t>(address) == 0) continue;  // no address yet (the A record did not come)
      if (std::find(reported_.begin(), reported_.end(), name) != reported_.end()) continue;
      reported_.push_back(name);
      PhoneInfo phone;
      phone.name = name;
      phone.number = mdns_->txt(i, "number");
      phone.address = address;
      phone.port = mdns_->port(i);
      if (heard_) heard_(phone);
    }
  }

  audio_tools::Task task_{"tinysip-phones", 4096, 1};
  mutable audio_tools::Mutex mutex_;  // guards number_, numberChanged_, browseNow_ and interval_: set by the GUI, read by the task
  HeardCallback heard_;
  TimeCallback time_;
  StopCallback stop_;
  std::optional<TinyMDNS> mdns_;  // created by begin(), used by the task
  String name_;
  String number_;                 // guarded by mutex_
  bool numberChanged_ = false;    // guarded by mutex_
  uint32_t lastQuery_ = 0;
  std::vector<String> reported_;  // the phones reported in this round (task only)
  bool browseNow_ = false;        // guarded by mutex_
  uint32_t interval_ = kDefaultIntervalMs;  // guarded by mutex_
  bool running_ = false;
};

}  // namespace tinysip

#endif  // TINYSIP_HAS_PHONE_DISCOVERY
