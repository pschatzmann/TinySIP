#pragma once
// State of the single call a SipClient handles (RFC 3261 section 12,
// simplified).

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

#include "TinySIP/SipMessage.h"
#include "TinySIP/SipSdp.h"

namespace tinysip {

enum class SipCallState : uint8_t {
  Idle = 0,   // no call
  Calling,    // outgoing INVITE sent, waiting for a response
  Ringing,    // outgoing call, remote side is ringing
  Incoming,   // incoming INVITE, waiting for answer() / reject()
  Connected,  // call established, media running
};

inline const char* sipCallStateName(SipCallState s) {
  switch (s) {
    case SipCallState::Idle:
      return "idle";
    case SipCallState::Calling:
      return "calling";
    case SipCallState::Ringing:
      return "ringing";
    case SipCallState::Incoming:
      return "incoming";
    case SipCallState::Connected:
      return "connected";
  }
  return "?";
}

/**
 * @brief State of one call: identifiers, CSeq and route set.
 *
 * The state of one call as seen from this side: the identifiers (Call-ID and
 * the two tags), the CSeq numbers, the remote target and the route set.
 * SipClient keeps one dialog per call and moves its state from Idle through the
 * call states.
 */
struct SipDialog {
  SipCallState state = SipCallState::Idle;
  bool outgoing = false;

  String callId;
  String localTag;
  String remoteTag;
  String localUri;      // our address of record, e.g. sip:alice@example.com
  String remoteUri;     // peer address of record
  String remoteTarget;  // Request-URI for requests we send in this dialog

  // Outgoing INVITE bookkeeping (needed for CANCEL, ACK and retries)
  String inviteUri;
  String inviteBranch;
  long inviteCSeq = 0;
  long localCSeq = 0;
  bool authTried = false;

  // Incoming INVITE: the request (to build the responses) and where it came
  // from
  SipMessage incoming;
  IPAddress peerIp;
  uint16_t peerPort = 0;

  // Direct dialog (no server in the path): the requests go to peerIp and
  // peerPort
  bool direct = false;

  SipSdpInfo remoteSdp;

  // ACK of our 2xx, resent when the peer repeats its 2xx
  String ackText;

  // Incoming: our 2xx is retransmitted until the ACK arrives
  bool okPending = false;
  String okText;
  uint32_t okNextAt = 0;
  uint32_t okInterval = 0;
  uint32_t okDeadline = 0;

  /// True while a call is in progress (not Idle).
  bool isActive() const { return state != SipCallState::Idle; }

  /// Clears the dialog back to Idle.
  void reset() {
    SipDialog fresh;
    *this = fresh;
  }
};

}  // namespace tinysip
