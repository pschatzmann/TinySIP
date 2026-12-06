#pragma once
// The jitter buffer of a call: the RTP packets that came in, in the order of their sequence numbers,
// played at the pace of the clock.
//
// The packets are kept coded (G.711 or G.722) and handed out in order, so a decoder with a state
// (G.722) sees them in order. G.711 and G.722 both have 8 bytes a millisecond: the clock counts bytes.
//
//   - Playing starts once two packets are in, or the first has waited the prefill time.
//   - A packet that is missing when its turn comes is lost (the caller conceals it); one that comes
//     after its turn is dropped.
//   - When the buffer runs empty, playing stops and starts again with the prefill.
//   - When the buffer has held more than kMaxExtra packets for a whole second, one packet is dropped:
//     the delay goes down again after the network was slow for a while.
//   - At most 40 ms are handed out at once: after loop() was not called for longer, the packets of
//     that time are dropped (the speaker played silence meanwhile; writing them would block).

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace tinysip {

/**
 * @brief Puts the RTP packets of a call in order and hands them out at the pace of the clock.
 *
 * push() takes a packet with its sequence number; playout() calls out(data, len) for each packet
 * whose time has come, and out(nullptr, len) for a lost one.
 */
class SipJitterBuffer {
 public:
  static constexpr size_t kSlots = 16;          // packets kept: 320 ms of 20 ms packets
  static constexpr size_t kSlotBytes = 480;     // the largest packet: 60 ms
  static constexpr uint32_t kBytesPerMs = 8;    // G.711 and G.722: 64 kbit/s
  static constexpr uint32_t kPrefillMs = 40;    // the delay before playing starts
  static constexpr size_t kPrefillPackets = 2;
  static constexpr size_t kMaxExtra = 3;        // packets more than the prefill that are tolerated
  // At most this much is handed out at once. After loop() was not called for longer, the speaker has
  // played silence meanwhile: the packets of that time are dropped, so the delay stays the same and the
  // speaker's buffer (only a few frames, it is the delay of the audio) is not written beyond its size,
  // which would block.
  static constexpr uint32_t kMaxCatchUpMs = 40;

  /// Forgets all packets: a new call
  void reset() {
    for (auto& s : slots_) s.used = false;
    count_ = 0;
    hasNext_ = false;
    playing_ = false;
    everPlayed_ = false;
    lost_ = late_ = dropped_ = 0;
  }

  /// Adds a packet; false when it is not kept (late, a duplicate or too large)
  bool push(uint16_t seq, const uint8_t* data, size_t len, uint32_t nowMs) {
    if (len == 0 || len > kSlotBytes) return false;
    if (!hasNext_) {
      nextSeq_ = seq;
      hasNext_ = true;
    }
    int32_t d = static_cast<int16_t>(static_cast<uint16_t>(seq - nextSeq_));
    if (d < -100 || d > 1000) {  // the sender started a new sequence
      for (auto& s : slots_) s.used = false;
      count_ = 0;
      playing_ = false;
      nextSeq_ = seq;
      d = 0;
    }
    if (d < 0 && !everPlayed_ && span(seq) < kSlots) {  // came before the first one: not late
      nextSeq_ = seq;
      d = 0;
    }
    if (d < 0) {
      late_++;
      return false;
    }
    if (d >= static_cast<int32_t>(kSlots)) {  // far ahead: the oldest packets make room
      const uint16_t first = static_cast<uint16_t>(seq - kSlots + 1);
      while (nextSeq_ != first) {
        if (take(nextSeq_)) dropped_++;
        nextSeq_++;
      }
    }
    Slot& s = slots_[seq % kSlots];
    if (s.used) {
      if (s.seq == seq) return false;  // a duplicate
      count_--;                        // cannot happen: the window is kSlots wide
    }
    s.used = true;
    s.seq = seq;
    s.len = len;
    memcpy(s.data, data, len);
    if (count_ == 0 && !playing_) firstAt_ = nowMs;
    count_++;
    return true;
  }

  /// Calls out(const uint8_t* data, size_t len) for each packet due by nowMs; data is nullptr for a
  /// lost packet, with the length of the packet before it
  template <typename Out>
  void playout(uint32_t nowMs, Out out) {
    if (!playing_) {
      if (count_ == 0) return;
      if (count_ < kPrefillPackets && nowMs - firstAt_ < kPrefillMs) return;
      playing_ = true;
      everPlayed_ = true;
      startMs_ = nowMs;
      playedBytes_ = 0;
      windowStart_ = nowMs;
      minCount_ = count_;
      if (!find(nextSeq_)) nextSeq_ = oldest();  // after a pause of the sender
    }
    uint64_t due = static_cast<uint64_t>(nowMs - startMs_) * kBytesPerMs;
    while (due > playedBytes_ + kMaxCatchUpMs * kBytesPerMs && count_ > 0) {  // loop() was not called for long
      Slot* s = find(nextSeq_);
      const size_t len = s ? s->len : lastLen_;
      if (s) {
        s->used = false;
        count_--;
        dropped_++;
      } else {
        lost_++;
      }
      playedBytes_ += len;
      nextSeq_++;
    }
    if (due > playedBytes_ + kMaxCatchUpMs * kBytesPerMs) playedBytes_ = due - kMaxCatchUpMs * kBytesPerMs;
    while (playedBytes_ < due) {
      if (count_ == 0) {  // ran empty: wait for the prefill again
        playing_ = false;
        return;
      }
      Slot* s = find(nextSeq_);
      if (s) {
        out(static_cast<const uint8_t*>(s->data), s->len);
        playedBytes_ += s->len;
        lastLen_ = s->len;
        s->used = false;
        count_--;
      } else {
        out(static_cast<const uint8_t*>(nullptr), lastLen_);
        playedBytes_ += lastLen_;
        lost_++;
      }
      nextSeq_++;
      if (count_ < minCount_) minCount_ = count_;
    }
    if (nowMs - windowStart_ >= 1000) {
      if (minCount_ > kMaxExtra && take(nextSeq_)) {  // the delay stayed high for a second
        nextSeq_++;
        dropped_++;
      }
      windowStart_ = nowMs;
      minCount_ = count_;
    }
  }

  /// Packets waiting to be played
  size_t count() const { return count_; }
  /// True while packets are played (after the prefill, until the buffer ran empty)
  bool isPlaying() const { return playing_; }
  /// Packets that were missing at their turn
  uint32_t lost() const { return lost_; }
  /// Packets that came after their turn
  uint32_t late() const { return late_; }
  /// Packets dropped to keep the delay down
  uint32_t dropped() const { return dropped_; }

 private:
  struct Slot {
    bool used = false;
    uint16_t seq = 0;
    size_t len = 0;
    uint8_t data[kSlotBytes];
  };
  Slot slots_[kSlots];
  size_t count_ = 0;
  uint16_t nextSeq_ = 0;
  bool hasNext_ = false;
  bool playing_ = false;
  bool everPlayed_ = false;  // since reset(): a packet before the first one is then late
  uint32_t firstAt_ = 0;
  uint32_t startMs_ = 0;
  uint64_t playedBytes_ = 0;
  size_t lastLen_ = 160;
  uint32_t windowStart_ = 0;
  size_t minCount_ = 0;
  uint32_t lost_ = 0;
  uint32_t late_ = 0;
  uint32_t dropped_ = 0;

  Slot* find(uint16_t seq) {
    Slot& s = slots_[seq % kSlots];
    return s.used && s.seq == seq ? &s : nullptr;
  }

  bool take(uint16_t seq) {
    Slot* s = find(seq);
    if (!s) return false;
    s->used = false;
    count_--;
    return true;
  }

  // The number of sequence numbers from seq to the newest packet kept
  size_t span(uint16_t seq) const {
    size_t n = 1;
    for (const auto& s : slots_) {
      if (!s.used) continue;
      const size_t d = static_cast<uint16_t>(s.seq - seq) + 1u;
      if (d > n) n = d;
    }
    return n;
  }

  uint16_t oldest() const {
    bool any = false;
    uint16_t best = 0;
    for (const auto& s : slots_) {
      if (!s.used) continue;
      if (!any || static_cast<int16_t>(static_cast<uint16_t>(s.seq - best)) < 0) best = s.seq;
      any = true;
    }
    return best;
  }
};

}  // namespace tinysip
