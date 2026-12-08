// Timer C of the server (RFC 3261 16.8): a forwarded INVITE that rings too long ends with a CANCEL to
// the callee, whose 487 goes to the caller. Built with a short Timer C (TINYSIP_INVITE_TIMEOUT_MS in
// tests/CMakeLists.txt): the other tests keep the default of 185 s.

#include <WiFiUdp.h>

#include <functional>
#include <vector>

#include "TestHarness.h"
#include "TinySIP.h"

using namespace tinysip;

namespace {

/// A raw SIP endpoint: sends requests as given and collects what arrives
struct RawEndpoint {
  WiFiUDP udp;
  SipTransport t;
  uint16_t port = 0;
  std::vector<SipMessage> inbox;

  bool begin(uint16_t p) {
    port = p;
    return t.begin(udp, p);
  }
  SipMessage request(const char* method, const String& uri, const String& branch, const String& callId) {
    SipMessage req = SipMessage::makeRequest(method, uri);
    req.prependHeader("Via", "SIP/2.0/UDP 127.0.0.1:" + String(port) + ";branch=" + branch);
    req.addHeader("From", "<sip:raw" + String(port) + "@127.0.0.1>;tag=t" + String(port));
    req.addHeader("To", "<" + uri + ">");
    req.addHeader("Call-ID", callId);
    req.addHeader("CSeq", String("1 ") + method);
    req.addHeader("Contact", "<sip:raw" + String(port) + "@127.0.0.1:" + String(port) + ">");
    req.addHeader("Max-Forwards", "70");
    return req;
  }
  void send(const SipMessage& m, uint16_t to) { t.send(IPAddress(127, 0, 0, 1), to, m); }
  void poll() {
    SipMessage msg;
    IPAddress ip;
    uint16_t p = 0;
    while (t.receive(msg, ip, p)) inbox.push_back(msg);
  }
  int count(const std::function<bool(const SipMessage&)>& match) const {
    int c = 0;
    for (const auto& m : inbox) c += match(m) ? 1 : 0;
    return c;
  }
  const SipMessage* find(const std::function<bool(const SipMessage&)>& match) const {
    for (const auto& m : inbox)
      if (match(m)) return &m;
    return nullptr;
  }
};

void runFor(SipServer& server, RawEndpoint& a, RawEndpoint& b, uint32_t ms) {
  const uint32_t start = millis();
  while (millis() - start < ms) {
    server.loop();
    a.poll();
    b.poll();
    delay(1);
  }
}

void registerBob(SipServer& server, RawEndpoint& caller, RawEndpoint& callee, uint16_t serverPort) {
  SipMessage reg = callee.request("REGISTER", "sip:127.0.0.1", "z9hG4bKregC", "regC@raw");
  reg.setHeader("From", "<sip:bob@127.0.0.1>;tag=rC");
  callee.send(reg, serverPort);
  runFor(server, caller, callee, 100);
  callee.inbox.clear();
}

bool isInvite(const SipMessage& m) { return m.isRequest && m.method == "INVITE"; }
bool isCancel(const SipMessage& m) { return m.isRequest && m.method == "CANCEL"; }

}  // namespace

// The callee rings longer than Timer C: it gets a CANCEL on the branch of the INVITE, the caller does
// not see the 200 to the CANCEL, and the callee's 487 reaches the caller
TEST_CASE(server_cancels_an_invite_that_rings_longer_than_timer_c) {
  WiFiUDP udpServer;
  SipServer server;
  CHECK(server.begin(udpServer, 15490, "127.0.0.1"));
  RawEndpoint caller, callee;
  CHECK(caller.begin(15491));
  CHECK(callee.begin(15492));
  registerBob(server, caller, callee, 15490);

  caller.send(caller.request("INVITE", "sip:bob@127.0.0.1", "z9hG4bKtc1", "tc1@raw"), 15490);
  runFor(server, caller, callee, 200);
  CHECK(callee.count(isInvite) == 1);
  if (callee.count(isInvite) != 1) return;
  const SipMessage invite = *callee.find(isInvite);
  SipMessage ringing = SipMessage::makeResponse(invite, 180);
  ringing.addToTag("calleeC");
  callee.t.send(IPAddress(127, 0, 0, 1), 15490, ringing);

  runFor(server, caller, callee, TINYSIP_INVITE_TIMEOUT_MS / 2);
  CHECK(callee.count(isCancel) == 0);  // still ringing
  runFor(server, caller, callee, TINYSIP_INVITE_TIMEOUT_MS);
  CHECK(callee.count(isCancel) == 1);
  const SipMessage* cancel = callee.find(isCancel);
  if (!cancel) return;
  CHECK_STR(cancel->topViaBranch(), invite.topViaBranch());
  CHECK_STR(cancel->callId(), invite.callId());
  CHECK(cancel->cseqNumber() == invite.cseqNumber());
  CHECK_STR(cancel->requestUri, invite.requestUri);

  // the callee answers the CANCEL and ends the INVITE with 487
  callee.t.send(IPAddress(127, 0, 0, 1), 15490, SipMessage::makeResponse(*cancel, 200));
  SipMessage terminated = SipMessage::makeResponse(invite, 487);
  terminated.addToTag("calleeC");
  callee.t.send(IPAddress(127, 0, 0, 1), 15490, terminated);
  runFor(server, caller, callee, 200);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 487; }) == 1);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 200; }) == 0);  // not the CANCEL's
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 408; }) == 0);
  server.end();
}

// A provisional response restarts Timer C: a callee that keeps sending 180s is not cancelled
TEST_CASE(each_provisional_response_restarts_timer_c) {
  WiFiUDP udpServer;
  SipServer server;
  CHECK(server.begin(udpServer, 15493, "127.0.0.1"));
  RawEndpoint caller, callee;
  CHECK(caller.begin(15494));
  CHECK(callee.begin(15495));
  registerBob(server, caller, callee, 15493);
  caller.send(caller.request("INVITE", "sip:bob@127.0.0.1", "z9hG4bKtc2", "tc2@raw"), 15493);
  runFor(server, caller, callee, 200);
  if (callee.count(isInvite) != 1) {
    CHECK(false);
    return;
  }
  const SipMessage invite = *callee.find(isInvite);
  SipMessage ringing = SipMessage::makeResponse(invite, 180);
  ringing.addToTag("calleeD");
  for (int i = 0; i < 4; i++) {  // 4 x half of Timer C: longer than Timer C in all
    callee.t.send(IPAddress(127, 0, 0, 1), 15493, ringing);
    runFor(server, caller, callee, TINYSIP_INVITE_TIMEOUT_MS / 2);
  }
  CHECK(callee.count(isCancel) == 0);
  SipMessage ok = SipMessage::makeResponse(invite, 200);
  ok.addToTag("calleeD");
  callee.t.send(IPAddress(127, 0, 0, 1), 15493, ok);
  runFor(server, caller, callee, 200);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 200; }) == 1);
  server.end();
}

// A callee that does not answer the CANCEL either: the caller gets 408 after 64*T1 more
// (slow: TINYSIP_LONG_TESTS=1)
TEST_CASE(a_callee_that_ignores_the_cancel_ends_with_408) {
  if (getenv("TINYSIP_LONG_TESTS") == nullptr) return;
  WiFiUDP udpServer;
  SipServer server;
  CHECK(server.begin(udpServer, 15496, "127.0.0.1"));
  RawEndpoint caller, callee;
  CHECK(caller.begin(15497));
  CHECK(callee.begin(15498));
  registerBob(server, caller, callee, 15496);
  caller.send(caller.request("INVITE", "sip:bob@127.0.0.1", "z9hG4bKtc3", "tc3@raw"), 15496);
  runFor(server, caller, callee, 200);
  if (callee.count(isInvite) != 1) {
    CHECK(false);
    return;
  }
  SipMessage ringing = SipMessage::makeResponse(*callee.find(isInvite), 180);
  ringing.addToTag("calleeE");
  callee.t.send(IPAddress(127, 0, 0, 1), 15496, ringing);
  runFor(server, caller, callee, TINYSIP_INVITE_TIMEOUT_MS + TINYSIP_TRANSACTION_TIMEOUT_MS + 1000);
  CHECK(callee.count(isCancel) == 1);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 408; }) == 1);
  server.end();
}

// The caller cancels a ringing call (RFC 3261 16.10): the server answers the CANCEL itself, the callee
// gets a CANCEL of the server on the branch of the forwarded INVITE, and the callee's 487 reaches the
// caller
TEST_CASE(the_callers_cancel_reaches_the_callee_on_the_branch_of_the_invite) {
  WiFiUDP udpServer;
  SipServer server;
  CHECK(server.begin(udpServer, 15480, "127.0.0.1"));
  RawEndpoint caller, callee;
  CHECK(caller.begin(15481));
  CHECK(callee.begin(15482));
  registerBob(server, caller, callee, 15480);
  const SipMessage callerInvite = caller.request("INVITE", "sip:bob@127.0.0.1", "z9hG4bKcc1", "cc1@raw");
  caller.send(callerInvite, 15480);
  runFor(server, caller, callee, 200);
  CHECK(callee.count(isInvite) == 1);
  if (callee.count(isInvite) != 1) return;
  const SipMessage invite = *callee.find(isInvite);
  SipMessage ringing = SipMessage::makeResponse(invite, 180);
  ringing.addToTag("calleeF");
  callee.t.send(IPAddress(127, 0, 0, 1), 15480, ringing);
  runFor(server, caller, callee, 100);

  // the caller's CANCEL: the branch and the CSeq number of its INVITE
  SipMessage cancel = caller.request("CANCEL", "sip:bob@127.0.0.1", "z9hG4bKcc1", "cc1@raw");
  cancel.removeHeader("Contact", 0);
  caller.send(cancel, 15480);
  runFor(server, caller, callee, 200);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 200 && m.cseqMethod() == "CANCEL"; }) == 1);
  CHECK(callee.count(isCancel) == 1);
  const SipMessage* forwarded = callee.find(isCancel);
  if (!forwarded) return;
  CHECK_STR(forwarded->topViaBranch(), invite.topViaBranch());
  CHECK(forwarded->cseqNumber() == invite.cseqNumber());

  // the callee answers the CANCEL (not seen by the caller) and ends the INVITE with 487
  callee.t.send(IPAddress(127, 0, 0, 1), 15480, SipMessage::makeResponse(*forwarded, 200));
  SipMessage terminated = SipMessage::makeResponse(invite, 487);
  terminated.addToTag("calleeF");
  callee.t.send(IPAddress(127, 0, 0, 1), 15480, terminated);
  runFor(server, caller, callee, 200);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 200 && m.cseqMethod() == "CANCEL"; }) == 1);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 487; }) == 1);

  // a retransmitted CANCEL is answered again, and the callee does not get a second one
  caller.send(cancel, 15480);
  runFor(server, caller, callee, 100);
  CHECK(callee.count(isCancel) == 1);
  server.end();
}
