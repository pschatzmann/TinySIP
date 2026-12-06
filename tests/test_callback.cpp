// Call back after a call that did not connect: alice calls bob, bob rejects (or alice gives up, or the
// call is answered and ended), and then bob calls alice back. The second call must ring at alice, and
// bob must see that it rings. Run through the server, and directly between the phones (no server).

#include <WiFiUdp.h>

#include <stdlib.h>

#include <functional>
#include <string>
#include <vector>

#include "TestHarness.h"
#include "TinySIP.h"

using namespace tinysip;

namespace {

/// Two phones that call each other: through a server, or directly (direct = true)
struct CallbackRig {
  WiFiUDP udpServer, udpAlice, udpBob;
  SipServer server;
  SipClient alice, bob;
  SipCallState aliceState = SipCallState::Idle;
  SipCallState bobState = SipCallState::Idle;
  bool aliceRegistered = false;
  bool bobRegistered = false;
  bool direct = false;

  explicit CallbackRig(bool directCalls) : direct(directCalls) {}

  bool start() {
    IPAddress lo(127, 0, 0, 1);
    alice.onCallState([this](SipCallState s, const String&) { aliceState = s; });
    bob.onCallState([this](SipCallState s, const String&) { bobState = s; });
    if (direct) {
      if (!alice.beginDirect(udpAlice, 15161, lo, "alice")) return false;
      if (!bob.beginDirect(udpBob, 15162, lo, "bob")) return false;
      return true;
    }
    alice.onRegistration([this](bool ok, int) { aliceRegistered = ok; });
    bob.onRegistration([this](bool ok, int) { bobRegistered = ok; });
    if (!server.begin(udpServer, 15160, "127.0.0.1")) return false;
    server.addUser("alice", "alice-secret");
    server.addUser("bob", "bob-secret");
    if (!alice.begin(udpAlice, 15161, lo, 15160, "127.0.0.1", "alice", "alice-secret")) return false;
    if (!bob.begin(udpBob, 15162, lo, 15160, "127.0.0.1", "bob", "bob-secret")) return false;
    return pumpUntil([&] { return aliceRegistered && bobRegistered; });
  }

  // the target of a call to alice or bob
  String aliceTarget() const { return direct ? "alice@127.0.0.1:15161" : "alice"; }
  String bobTarget() const { return direct ? "bob@127.0.0.1:15162" : "bob"; }

  void step() {
    if (!direct) server.loop();
    alice.loop();
    bob.loop();
    delay(1);
  }

  /// Runs the phones until cond is true or the time is over
  bool pumpUntil(const std::function<bool()>& cond, uint32_t timeoutMs = 3000) {
    const uint32_t start = millis();
    while (!cond()) {
      if (millis() - start > timeoutMs) return false;
      step();
    }
    return true;
  }

  /// Runs the phones for ms (to let late packets arrive)
  void pumpFor(uint32_t ms) {
    const uint32_t start = millis();
    while (millis() - start < ms) step();
  }

  bool bothIdle() {
    return pumpUntil([&] { return aliceState == SipCallState::Idle && bobState == SipCallState::Idle; });
  }

  /// from calls to: the callee shows the incoming call, the caller sees it ringing
  bool rings(SipClient& from, SipCallState& fromState, SipCallState& toState, const String& target) {
    if (!from.call(target)) return false;
    return pumpUntil([&] { return toState == SipCallState::Incoming && fromState == SipCallState::Ringing; });
  }
};

/// The call back of each case: bob calls alice, it rings at both ends, alice answers and hangs up
void checkCallBack(CallbackRig& rig) {
  CHECK(rig.rings(rig.bob, rig.bobState, rig.aliceState, rig.aliceTarget()));
  CHECK(rig.alice.answer());
  CHECK(rig.pumpUntil(
      [&] { return rig.aliceState == SipCallState::Connected && rig.bobState == SipCallState::Connected; }));
  CHECK(rig.alice.hangup());
  CHECK(rig.bothIdle());
}

void rejectThenCallBack(bool direct, bool immediately) {
  CallbackRig rig(direct);
  CHECK(rig.start());
  CHECK(rig.rings(rig.alice, rig.aliceState, rig.bobState, rig.bobTarget()));
  CHECK(rig.bob.hangup());  // reject
  if (immediately) {
    // bob calls back at once: alice may not have seen the rejection yet
    CHECK(rig.pumpUntil([&] { return rig.bobState == SipCallState::Idle; }));
  } else {
    CHECK(rig.bothIdle());
    rig.pumpFor(200);
  }
  checkCallBack(rig);
}

void cancelThenCallBack(bool direct) {
  CallbackRig rig(direct);
  CHECK(rig.start());
  CHECK(rig.rings(rig.alice, rig.aliceState, rig.bobState, rig.bobTarget()));
  CHECK(rig.alice.hangup());  // alice gives up: CANCEL
  CHECK(rig.bothIdle());
  rig.pumpFor(200);
  checkCallBack(rig);
}

void endedThenCallBack(bool direct) {
  CallbackRig rig(direct);
  CHECK(rig.start());
  CHECK(rig.rings(rig.alice, rig.aliceState, rig.bobState, rig.bobTarget()));
  CHECK(rig.bob.answer());
  CHECK(rig.pumpUntil(
      [&] { return rig.aliceState == SipCallState::Connected && rig.bobState == SipCallState::Connected; }));
  CHECK(rig.bob.hangup());
  CHECK(rig.bothIdle());
  checkCallBack(rig);
}

/// Several calls and rejections in a row, each answered by a call back
void repeatedCallBacks(bool direct) {
  CallbackRig rig(direct);
  CHECK(rig.start());
  for (int i = 0; i < 5; i++) {
    CHECK(rig.rings(rig.alice, rig.aliceState, rig.bobState, rig.bobTarget()));
    CHECK(rig.bob.hangup());
    CHECK(rig.bothIdle());
    CHECK(rig.rings(rig.bob, rig.bobState, rig.aliceState, rig.aliceTarget()));
    CHECK(rig.alice.hangup());
    CHECK(rig.bothIdle());
  }
  checkCallBack(rig);
}

/// Many calls, each rejected, in less time than the transaction timeout (32 s): the transactions of
/// the finished calls must not fill the tables of the server and the phones (the server answered 503)
void manyRejectedCalls(bool direct) {
  CallbackRig rig(direct);
  CHECK(rig.start());
  for (int i = 0; i < 3 * TINYSIP_MAX_TRANSACTIONS; i++) {
    const bool aliceCalls = (i % 2) == 0;
    SipClient& caller = aliceCalls ? rig.alice : rig.bob;
    SipClient& callee = aliceCalls ? rig.bob : rig.alice;
    SipCallState& callerState = aliceCalls ? rig.aliceState : rig.bobState;
    SipCallState& calleeState = aliceCalls ? rig.bobState : rig.aliceState;
    const bool rang = rig.rings(caller, callerState, calleeState, aliceCalls ? rig.bobTarget() : rig.aliceTarget());
    CHECK(rang);
    if (!rang) {
      printf("    call %d did not ring\n", i);
      return;
    }
    CHECK(callee.reject());
    CHECK(rig.bothIdle());
  }
  checkCallBack(rig);
}

/// A caller made of a raw UDP socket: sends an INVITE (the same text again for a retransmission)
/// and collects the status codes of the answers
struct RawCaller {
  WiFiUDP udp;
  String invite;

  bool begin(uint16_t port) { return udp.begin(port); }

  void makeInvite(uint16_t calleePort, uint16_t port) {
    invite = "INVITE sip:bob@127.0.0.1:" + String(calleePort) + " SIP/2.0\r\n"
             "Via: SIP/2.0/UDP 127.0.0.1:" + String(port) + ";branch=z9hG4bKraw1\r\n"
             "Max-Forwards: 70\r\n"
             "From: <sip:carol@127.0.0.1>;tag=rawtag\r\n"
             "To: <sip:bob@127.0.0.1>\r\n"
             "Call-ID: raw-retransmit@test\r\n"
             "CSeq: 1 INVITE\r\n"
             "Contact: <sip:carol@127.0.0.1:" + String(port) + ">\r\n"
             "Content-Type: application/sdp\r\n";
    const String sdp = "v=0\r\no=- 1 1 IN IP4 127.0.0.1\r\ns=-\r\nc=IN IP4 127.0.0.1\r\nt=0 0\r\n"
                       "m=audio 40000 RTP/AVP 0\r\na=rtpmap:0 PCMU/8000\r\n";
    invite += "Content-Length: " + String(sdp.length()) + "\r\n\r\n" + sdp;
  }

  void send(uint16_t calleePort) {
    udp.beginPacket(IPAddress(127, 0, 0, 1), calleePort);
    udp.write(reinterpret_cast<const uint8_t*>(invite.c_str()), invite.length());
    udp.endPacket();
  }

  /// The status codes received so far (e.g. 180, 603)
  std::vector<int> codes;
  void poll() {
    while (int n = udp.parsePacket()) {
      std::string text(static_cast<size_t>(n), '\0');
      udp.read(reinterpret_cast<uint8_t*>(&text[0]), n);
      if (text.rfind("SIP/2.0 ", 0) == 0) codes.push_back(atoi(text.c_str() + 8));
    }
  }
  int count(int code) const {
    int c = 0;
    for (int v : codes) c += v == code;
    return c;
  }
};

}  // namespace

// Without a server there is no 100 Trying: a caller that has not seen the 180 yet sends its INVITE
// again. That is the same call (it was answered with 486 Busy, and the caller ended the call while
// the callee was ringing), and after a rejection it must not ring again.
TEST_CASE(direct_retransmitted_invite_is_not_a_new_call) {
  WiFiUDP udpBob;
  SipClient bob;
  SipCallState bobState = SipCallState::Idle;
  int incomingCount = 0;
  bob.onCallState([&](SipCallState s, const String&) {
    bobState = s;
    if (s == SipCallState::Incoming) incomingCount++;
  });
  CHECK(bob.beginDirect(udpBob, 15262, IPAddress(127, 0, 0, 1), "bob"));
  RawCaller carol;
  CHECK(carol.begin(15263));
  carol.makeInvite(15262, 15263);
  auto pump = [&](uint32_t ms) {
    const uint32_t start = millis();
    while (millis() - start < ms) {
      bob.loop();
      carol.poll();
      delay(1);
    }
  };

  carol.send(15262);
  pump(100);
  CHECK(bobState == SipCallState::Incoming);
  carol.send(15262);  // the retransmission
  pump(100);
  CHECK(bobState == SipCallState::Incoming);
  CHECK(incomingCount == 1);
  CHECK(carol.count(486) == 0);
  CHECK(carol.count(180) == 2);

  CHECK(bob.reject());
  pump(100);
  CHECK(carol.count(603) == 1);
  carol.send(15262);  // a late retransmission after the rejection
  pump(100);
  CHECK(bobState == SipCallState::Idle);
  CHECK(incomingCount == 1);
  CHECK(carol.count(603) == 2);  // the rejection again, so the caller stops
  bob.end();
}

TEST_CASE(callback_server_many_rejected_calls) { manyRejectedCalls(false); }
TEST_CASE(callback_direct_many_rejected_calls) { manyRejectedCalls(true); }

TEST_CASE(transaction_table_reuses_completed_entries) {
  SipTransactionTable table;
  const uint32_t now = 1000;
  for (auto& e : table.entries) {
    SipTransaction* tx = table.create(SipTransaction::Server, now);
    CHECK(tx != nullptr);
    (void)e;
  }
  CHECK(table.create(SipTransaction::Server, now) == nullptr);  // all open: full
  table.entries[3].completed = true;
  SipTransaction* reused = table.create(SipTransaction::Client, now);
  CHECK(reused == &table.entries[3]);  // the completed one is taken
  CHECK(reused->role == SipTransaction::Client && !reused->completed);
}

TEST_CASE(transaction_table_frees_completed_after_linger) {
  SipTransactionTable table;
  SipTransaction* tx = table.create(SipTransaction::Client, 0);
  CHECK(tx != nullptr);
  tx->completed = true;
  table.expire(100);  // the linger starts here
  CHECK(table.count() == 1);
  table.expire(100 + TINYSIP_TRANSACTION_LINGER_MS - 1);
  CHECK(table.count() == 1);
  table.expire(100 + TINYSIP_TRANSACTION_LINGER_MS);
  CHECK(table.count() == 0);  // long before the 32 s timeout
}

TEST_CASE(callback_server_reject_then_call_back) { rejectThenCallBack(false, false); }
TEST_CASE(callback_server_reject_then_call_back_at_once) { rejectThenCallBack(false, true); }
TEST_CASE(callback_server_cancel_then_call_back) { cancelThenCallBack(false); }
TEST_CASE(callback_server_ended_then_call_back) { endedThenCallBack(false); }
TEST_CASE(callback_server_repeated) { repeatedCallBacks(false); }

TEST_CASE(callback_direct_reject_then_call_back) { rejectThenCallBack(true, false); }
TEST_CASE(callback_direct_reject_then_call_back_at_once) { rejectThenCallBack(true, true); }
TEST_CASE(callback_direct_cancel_then_call_back) { cancelThenCallBack(true); }
TEST_CASE(callback_direct_ended_then_call_back) { endedThenCallBack(true); }
TEST_CASE(callback_direct_repeated) { repeatedCallBacks(true); }
