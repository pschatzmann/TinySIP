#pragma once
// Transaction bookkeeping (RFC 3261 section 17), simplified for UDP:
//  - client transactions keep the request and retransmit it with the T1/T2
//    back-off until a final response arrives or the 64*T1 timeout expires
//  - server transactions remember where a forwarded request came from, so the
//    responses can be routed back, and detect retransmitted requests; a forwarded
//    INVITE is retransmitted towards the callee until it answers

#include "TinySIP/SipLogger.h"
#include <stddef.h>
#include <stdint.h>
#include <Arduino.h>

#include "TinySIP/SipConfig.h"

namespace tinysip {

/**
 * @brief One SIP transaction (RFC 3261).
 *
 * One SIP transaction (RFC 3261): a request sent by this side (client role) or
 * received from the peer (server role), with its state, its branch and its
 * retransmission timers.  The timers run on millis().
 */
struct SipTransaction {
  enum Role : uint8_t { Free = 0, Client, Server };

  Role role = Free;
  String branch;      // our top Via branch: the key of the transaction
  String method;      // request method
  String origBranch;  // server: branch of the request as it came in (duplicate detection)
  IPAddress ip;       // client: peer we send to; server: where responses are sent
  uint16_t port = 0;
  String data;        // client: request text (retransmitted); server: last response
  bool retransmit = false;
  bool completed = false;  // final response seen
  bool lingering = false;  // completed, and the deadline was shortened to the linger time
  uint32_t nextAt = 0;     // next retransmission (client)
  uint32_t interval = 0;   // current retransmission interval (client)
  uint32_t deadline = 0;   // entry is freed after this time
  // server: a forwarded INVITE, retransmitted towards the callee until it answers (Timer A/B)
  String forwarded;        // the request as it was forwarded (empty: not retransmitted)
  IPAddress forwardIp;     // where it was forwarded to
  uint16_t forwardPort = 0;
  uint32_t giveUpAt = 0;   // no answer by then: the caller gets 408 (ringing: the callee gets a CANCEL)
  bool ringing = false;    // the callee answered with a provisional response: no retransmissions (Timer C)
  bool cancelled = false;  // Timer C fired: the callee got a CANCEL, its 487 goes to the caller
};

/**
 * @brief The open transactions, looked up by branch.
 *
 * create() adds one, expire() drops the ones that timed out, and the find
 * functions return a client transaction, a server transaction, or the
 * transaction a retransmission belongs to.
 */
class SipTransactionTable {
 public:
  SipTransaction entries[TINYSIP_MAX_TRANSACTIONS];

  /// Allocates a free entry (expired entries are reused). When the table is full, the completed
  /// transaction that would be freed first is reused. nullptr when every entry is still open.
  SipTransaction* create(SipTransaction::Role role, uint32_t now) {
    expire(now);
    SipTransaction* slot = nullptr;
    for (auto& e : entries) {
      if (e.role == SipTransaction::Free) {
        slot = &e;
        break;
      }
    }
    if (!slot) {
      for (auto& e : entries) {  // the oldest completed one: its final response is there already
        if (e.completed && (!slot || (int32_t)(e.deadline - slot->deadline) < 0)) slot = &e;
      }
      if (slot) SIP_LOG_DEBUG("SipTransaction", "table full: completed " + slot->method + " reused");
    }
    if (!slot) {
      SIP_LOG_ERROR("SipTransaction", "transaction table full");
      return nullptr;
    }
    *slot = SipTransaction();
    slot->role = role;
    slot->deadline = now + TINYSIP_TRANSACTION_TIMEOUT_MS;
    return slot;
  }

  /// Client transaction with this branch and method. CANCEL shares the branch
  /// of the INVITE it cancels, so the method is part of the key.
  SipTransaction* findClient(const String& branch, const String& method) {
    if (branch.length() == 0) return nullptr;
    for (auto& e : entries) {
      if (e.role == SipTransaction::Client && e.branch == branch && e.method == method) {
        return &e;
      }
    }
    return nullptr;
  }

  /// Server transaction (forwarded request) with this branch
  SipTransaction* findServer(const String& branch) {
    if (branch.length() == 0) return nullptr;
    for (auto& e : entries) {
      if (e.role == SipTransaction::Server && e.branch == branch) return &e;
    }
    return nullptr;
  }

  /// Server: a retransmission of a request we already forwarded
  SipTransaction* findRetransmission(const String& origBranch, const String& method,
                                     const IPAddress& ip, uint16_t port) {
    if (origBranch.length() == 0) return nullptr;
    for (auto& e : entries) {
      if (e.role == SipTransaction::Server && e.origBranch == origBranch &&
          e.method == method && e.ip == ip && e.port == port) {
        return &e;
      }
    }
    return nullptr;
  }

  /// Frees the transactions that have timed out at time now. A completed transaction is kept for
  /// TINYSIP_TRANSACTION_LINGER_MS from here (not the whole timeout): it only answers retransmissions.
  void expire(uint32_t now) {
    for (auto& e : entries) {
      if (e.role == SipTransaction::Free) continue;
      if (e.completed && !e.lingering) {
        e.lingering = true;
        const uint32_t linger = now + TINYSIP_TRANSACTION_LINGER_MS;
        if ((int32_t)(linger - e.deadline) < 0) e.deadline = linger;
      }
      if ((int32_t)(now - e.deadline) >= 0) e.role = SipTransaction::Free;
    }
  }

  /// The number of transactions in use.
  size_t count() const {
    size_t c = 0;
    for (const auto& e : entries) {
      if (e.role != SipTransaction::Free) c++;
    }
    return c;
  }
};

}  // namespace tinysip
