// Integration tests: a SipServer and SipClients talking over real UDP sockets
// on the loopback interface (Arduino-Emulator WiFiUDP).

#include <WiFiUdp.h>

#include <functional>

#include "TestHarness.h"
#include "TinySIP.h"

using namespace tinysip;

namespace {

// The whole deployment in one process: server, alice, bob and a stranger
struct Rig {
  WiFiUDP udpServer, udpAlice, udpBob, udpEve, udpDana;
  SipServer server;
  SipClient alice, bob, eve, dana;  // dana is started by the transfer test

  SipCallState aliceState = SipCallState::Idle;
  SipCallState bobState = SipCallState::Idle;
  String bobPeer;
  bool aliceRegistered = false;
  bool bobRegistered = false;
  int eveCode = 0;

  bool start() {
    IPAddress lo(127, 0, 0, 1);
    if (!server.begin(udpServer, 15060, "127.0.0.1")) return false;
    server.addUser("alice", "alice-secret");  // numbered by the server (100)
    server.addUser("bob", "bob-secret");      // numbered by the server (101): the tests use 102
    server.setExtension("bob", "102");

    alice.onCallState([this](SipCallState s, const String&) { aliceState = s; });
    bob.onCallState([this](SipCallState s, const String& peer) {
      bobState = s;
      if (s == SipCallState::Incoming) bobPeer = peer;
    });
    alice.onRegistration([this](bool ok, int) { aliceRegistered = ok; });
    bob.onRegistration([this](bool ok, int) { bobRegistered = ok; });
    eve.onRegistration([this](bool ok, int code) {
      if (!ok) eveCode = code;
    });

    if (!alice.begin(udpAlice, 15061, lo, 15060, "127.0.0.1", "alice", "alice-secret")) return false;
    if (!bob.begin(udpBob, 15062, lo, 15060, "127.0.0.1", "bob", "bob-secret")) return false;
    return true;
  }

  void step() {
    server.loop();
    alice.loop();
    bob.loop();
    eve.loop();
    dana.loop();
    delay(1);
  }
};

/// Runs the rig until cond is true or the time is over
bool pumpUntil(Rig& rig, const std::function<bool()>& cond, uint32_t timeoutMs = 3000) {
  uint32_t start = millis();
  while (!cond()) {
    if (millis() - start > timeoutMs) return false;
    rig.step();
  }
  return true;
}

}  // namespace

TEST_CASE(loopback_register_call_and_hangup) {
  Rig rig;
  CHECK(rig.start());

  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
  CHECK(rig.alice.isRegistered());
  CHECK(rig.server.bindingCount() == 2);

  // alice calls bob
  CHECK(rig.alice.call("bob"));
  CHECK(pumpUntil(rig, [&] { return rig.bobState == SipCallState::Incoming; }));
  CHECK(rig.bobPeer.indexOf("alice") >= 0);

  CHECK(rig.bob.answer());
  CHECK(pumpUntil(rig, [&] {
    return rig.aliceState == SipCallState::Connected && rig.bobState == SipCallState::Connected;
  }));
  CHECK(rig.alice.remoteMedia().valid);
  CHECK(rig.alice.remoteMedia().payloadType == SipSdp::PT_PCMU);

  // alice hangs up: BYE is routed to bob
  CHECK(rig.alice.hangup());
  CHECK(pumpUntil(rig, [&] {
    return rig.bobState == SipCallState::Idle && rig.aliceState == SipCallState::Idle;
  }));

  // a second call, rejected by bob
  CHECK(rig.bob.call("alice"));
  CHECK(pumpUntil(rig, [&] { return rig.aliceState == SipCallState::Incoming; }));
  CHECK(rig.alice.reject(486));
  CHECK(pumpUntil(rig, [&] {
    return rig.aliceState == SipCallState::Idle && rig.bobState == SipCallState::Idle;
  }));
}

TEST_CASE(loopback_cancel_while_ringing) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));

  CHECK(rig.alice.call("bob"));
  CHECK(pumpUntil(rig, [&] { return rig.bobState == SipCallState::Incoming; }));
  // alice gives up before bob answers: CANCEL -> 487 -> both idle
  CHECK(rig.alice.hangup());
  CHECK(pumpUntil(rig, [&] {
    return rig.aliceState == SipCallState::Idle && rig.bobState == SipCallState::Idle;
  }));
}

TEST_CASE(loopback_unknown_user_gets_404) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));

  CHECK(rig.alice.call("nobody"));
  CHECK(pumpUntil(rig, [&] { return rig.aliceState == SipCallState::Idle; }));
  CHECK(!rig.alice.hangup());
}

TEST_CASE(loopback_wrong_password_is_refused) {
  Rig rig;
  rig.server.setAuthRequired(true);  // registration is open by default
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));

  CHECK(rig.eve.begin(rig.udpEve, 15063, IPAddress(127, 0, 0, 1), 15060, "127.0.0.1", "bob",
                      "wrong-password"));
  CHECK(pumpUntil(rig, [&] { return rig.eveCode != 0; }));
  CHECK(rig.eveCode == 403);
  CHECK(!rig.eve.isRegistered());
  CHECK(rig.server.bindingCount() == 2);  // bob's binding is untouched
}

TEST_CASE(loopback_unregister_removes_binding) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
  CHECK(rig.server.bindingCount() == 2);

  rig.alice.unregister();
  CHECK(pumpUntil(rig, [&] { return rig.server.bindingCount() == 1; }));
  CHECK(!rig.alice.isRegistered());
}

#if defined(TINYSIP_HAS_JSON)
class LoopPrint : public Print {
 public:
  String text;
  size_t write(uint8_t c) override {
    text += static_cast<char>(c);
    return 1;
  }
  size_t write(const uint8_t* buf, size_t n) override {
    for (size_t i = 0; i < n; i++) text += static_cast<char>(buf[i]);
    return n;
  }
};
#endif

TEST_CASE(loopback_self_registration_creates_account) {
  Rig rig;
  rig.server.setAuthRequired(true);
  rig.server.setSelfRegistration(true);
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));

  // carol is not an account yet: she registers with the password she chooses
  rig.eve.setSelfRegistration(true);
  CHECK(rig.eve.begin(rig.udpEve, 15063, IPAddress(127, 0, 0, 1), 15060, "127.0.0.1", "carol",
                      "carol-pass"));
  CHECK(pumpUntil(rig, [&] { return rig.eve.isRegistered(); }));
  CHECK(rig.server.bindingCount() == 3);
#if defined(TINYSIP_HAS_JSON)
  LoopPrint saved;
  CHECK(rig.server.saveUsers(saved));
  CHECK(saved.text.indexOf("\"carol\"") >= 0);
#endif
}

TEST_CASE(loopback_unknown_user_without_self_registration_is_refused) {
  Rig rig;
  rig.server.setAuthRequired(true);
  rig.server.setSelfRegistration(false);  // the default is on: here the server must not create accounts
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));

  rig.eve.setSelfRegistration(true);  // sends a password, but the server does not create accounts
  CHECK(rig.eve.begin(rig.udpEve, 15063, IPAddress(127, 0, 0, 1), 15060, "127.0.0.1", "carol",
                      "carol-pass"));
  CHECK(pumpUntil(rig, [&] { return rig.eveCode != 0; }));
  CHECK(rig.eveCode == 403);
  CHECK(!rig.eve.isRegistered());
  CHECK(rig.server.bindingCount() == 2);
}

TEST_CASE(mdns_advertises_and_discovers_sip_server) {
  // a unique instance name: other SIP servers on the network do not disturb the test
  WiFiUDP udpResponder, udpSearch;
  const IPAddress local(127, 0, 0, 1);
  TinyMDNS responder(udpResponder, local);
  CHECK(responder.begin("tinysip-test"));
  CHECK(responder.addService("tinysip-test", "sip", "udp", 15060));
  TinyMDNS finder(udpSearch, local);
  CHECK(finder.begin("tinysip-finder-test"));
  // the server announces itself when update() runs; queryService() collects the announcements
  int found = 0;
  uint32_t start = millis();
  while (found == 0 && millis() - start < 5000) {
    responder.update();
    found = finder.queryService("sip", "udp", 200);
  }
  CHECK(found > 0);
  CHECK(finder.instanceName(0) == "tinysip-test._sip._udp.local");
  CHECK(finder.IP(0) == local);
  CHECK(finder.port(0) == 15060);
  finder.end();
  responder.end();
}

#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
TEST_CASE(phones_find_each_other_in_the_background) {
  // two phones on the LAN, each with its own background task. What a task hears goes into the
  // phone's address list (the list locks itself); each list gets the other phone, never its own
  WiFiUDP udpA, udpB;
  ContactList listA("alice", 16), listB("bob", 16);
  PhoneDiscovery alice, bob;
  alice.onHeard([&listA](const PhoneInfo& p) { listA.discovered(p, millis()); });
  bob.onHeard([&listB](const PhoneInfo& p) { listB.discovered(p, millis()); });
  CHECK(alice.begin(udpA, "alice", "101", IPAddress(127, 0, 0, 1), 15090));
  CHECK(bob.begin(udpB, "bob", "102", IPAddress(127, 0, 0, 1), 15091));
  auto find = [](ContactList& list, const char* name, PhoneContact& out) {
    for (const auto& r : list.rows()) {
      if (r.name == name && r.has(kSourceDiscovery)) {
        out = r;
        return true;
      }
    }
    return false;
  };
  PhoneContact seenByAlice, seenByBob;
  uint32_t start = millis();
  while (millis() - start < 5000 && !(find(listA, "bob", seenByAlice) && find(listB, "alice", seenByBob))) {
    delay(10);
  }
  CHECK(find(listA, "bob", seenByAlice));
  CHECK(find(listB, "alice", seenByBob));
  CHECK(seenByAlice.address == IPAddress(127, 0, 0, 1));
  CHECK(seenByAlice.port == 15091);
  CHECK(seenByBob.port == 15090);
  CHECK(seenByAlice.number() == "102");  // the number travels in the TXT record
  CHECK(seenByBob.number() == "101");
  CHECK(!find(listA, "alice", seenByAlice));  // never lists itself
  alice.end();
  CHECK(!alice.isRunning());
  bob.end();
}
#endif

TEST_CASE(loopback_presence_subscribe_and_notify) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));

  // alice watches bob (registered) and carol (not registered)
  int bobNotifications = 0;
  int carolNotifications = 0;
  bool bobOpen = false;
  bool carolOpen = true;
  rig.alice.onPresence([&](const String& user, bool open) {
    if (user == "bob") {
      bobNotifications++;
      bobOpen = open;
    } else if (user == "carol") {
      carolNotifications++;
      carolOpen = open;
    }
  });
  CHECK(rig.alice.subscribe("bob"));
  CHECK(rig.alice.subscribe("carol"));
  CHECK(pumpUntil(rig, [&] { return bobNotifications > 0 && carolNotifications > 0; }));
  CHECK(bobOpen);
  CHECK(rig.alice.isPresenceOpen("bob"));
  CHECK(!carolOpen);
  CHECK(!rig.alice.isPresenceOpen("carol"));

  // bob goes offline: the server notifies the change
  int before = bobNotifications;
  rig.bob.unregister();
  CHECK(pumpUntil(rig, [&] { return bobNotifications > before; }));
  CHECK(!bobOpen);
  CHECK(!rig.alice.isPresenceOpen("bob"));

  // bob comes back
  before = bobNotifications;
  CHECK(rig.bob.registerNow());
  CHECK(pumpUntil(rig, [&] { return bobNotifications > before && bobOpen; }));
  CHECK(rig.alice.isPresenceOpen("bob"));

  // after unsubscribing no more notifications arrive for bob
  rig.alice.unsubscribe("bob");
  CHECK(!rig.alice.isPresenceOpen("bob"));
  CHECK(pumpUntil(rig, [&] { return rig.server.subscriptionCount() == 1; }));  // carol's remains
  before = bobNotifications;
  rig.bob.unregister();
  for (int i = 0; i < 200; i++) rig.step();
  CHECK(bobNotifications == before);
}

TEST_CASE(loopback_directory_lists_all_users) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
  rig.server.addUser("carol", "carol-secret");  // an account that never registers

  std::vector<SipClient::UserEntry> list;
  int answers = 0;
  rig.alice.onDirectory([&](const std::vector<SipClient::UserEntry>& users) {
    list = users;
    answers++;
  });
  CHECK(rig.alice.subscribeDirectory());
  CHECK(pumpUntil(rig, [&] { return answers == 1; }));
  // the numbers are assigned by the server: every account has one, and they differ
  for (size_t i = 0; i < list.size(); i++) {
    CHECK(list[i].number.length() == 3);
    for (size_t j = i + 1; j < list.size(); j++) CHECK(list[i].number != list[j].number);
  }

  auto stateOf = [&](const char* name, bool& found) {
    for (const auto& u : list) {
      if (u.name == name) {
        found = true;
        return u.online;
      }
    }
    found = false;
    return false;
  };
  bool found = false;
  CHECK(list.size() == 3);
  CHECK(stateOf("bob", found) && found);
  CHECK(stateOf("alice", found) && found);
  CHECK(!stateOf("carol", found) && found);

  // bob goes offline: the next list says so
  rig.bob.unregister();
  CHECK(pumpUntil(rig, [&] { return rig.server.bindingCount() == 1; }));
  // no request: the server pushes the changed directory to the subscriber
  CHECK(pumpUntil(rig, [&] { return answers == 2; }));
  CHECK(!stateOf("bob", found) && found);
}

namespace {

// An INVITE as a caller (or the provider) sends it
SipMessage makeInvite(const String& requestUri, const String& callId, const String& branch) {
  SipMessage m = SipMessage::makeRequest("INVITE", requestUri);
  m.prependHeader("Via", "SIP/2.0/UDP 127.0.0.1:15071;branch=" + branch);
  m.addHeader("From", "<sip:+4930999@127.0.0.1>;tag=caller");
  m.addHeader("To", "<" + requestUri + ">");
  m.addHeader("Call-ID", callId);
  m.addHeader("CSeq", "1 INVITE");
  m.addHeader("Contact", "<sip:caller@127.0.0.1:15071>");
  return m;
}

/// Receives on t (while the rig runs) until match(msg) is true
bool waitForMessage(Rig& rig, SipTransport& t, const std::function<bool(const SipMessage&)>& match,
                    SipMessage& out, uint32_t timeoutMs = 3000) {
  uint32_t start = millis();
  while (millis() - start < timeoutMs) {
    rig.step();
    SipMessage msg;
    IPAddress ip;
    uint16_t p = 0;
    while (t.receive(msg, ip, p)) {
      if (match(msg)) {
        out = msg;
        return true;
      }
    }
  }
  return false;
}

}  // namespace

TEST_CASE(loopback_provider_call_reaches_extension_or_receptionist) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));

  CHECK(rig.server.setExtension("alice", "101"));
  CHECK(!rig.server.setExtension("alice", "10a"));  // digits only
  CHECK(!rig.server.setExtension("nobody", "102"));  // no such user
  rig.server.setTrunkNumber("+4930111");
  rig.server.setReceptionist("bob");
  CHECK(rig.server.extensionLengthOf() == 3);

  WiFiUDP udpProvider;
  SipTransport provider;
  CHECK(provider.begin(udpProvider, 15070));
  rig.server.setTrunk(IPAddress(127, 0, 0, 1), 15070, "", "");

  String routed;
  rig.server.onRouted([&](const String&, const String&, const String& to) { routed = to; });

  struct Case {
    const char* uri;
    const char* expect;
  };
  const Case cases[] = {
      {"sip:+4930111101@127.0.0.1", "alice"},  // trunk number + extension 101
      {"sip:+4930111@127.0.0.1", "bob"},       // no digits: the receptionist
      {"sip:+49301119@127.0.0.1", "bob"},      // one digit: the receptionist
      {"sip:+4930111999@127.0.0.1", "bob"},    // unknown extension: the receptionist
  };
  int n = 0;
  for (const Case& c : cases) {
    routed = "";
    provider.send(IPAddress(127, 0, 0, 1), 15060, makeInvite(c.uri, "in" + String(n), "z9hG4bKin" + String(n)));
    CHECK(pumpUntil(rig, [&] { return routed.length() > 0; }));
    CHECK(routed == c.expect);
    n++;
  }

  // a phone of the server calls an extension directly
  WiFiUDP udpStranger;
  SipTransport stranger;
  CHECK(stranger.begin(udpStranger, 15071));
  routed = "";
  stranger.send(IPAddress(127, 0, 0, 1), 15060, makeInvite("sip:101@127.0.0.1", "int1", "z9hG4bKint1"));
  CHECK(pumpUntil(rig, [&] { return routed.length() > 0; }));
  CHECK(routed == "alice");
}

TEST_CASE(loopback_outbound_call_goes_to_trunk_and_answers_challenge) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered; }));

  WiFiUDP udpProvider;
  SipTransport provider;
  CHECK(provider.begin(udpProvider, 15070));
  rig.server.setTrunk(IPAddress(127, 0, 0, 1), 15070, "trunk", "trunk-secret");

  WiFiUDP udpStranger;
  SipTransport stranger;
  CHECK(stranger.begin(udpStranger, 15071));
  stranger.send(IPAddress(127, 0, 0, 1), 15060, makeInvite("sip:+4912345@127.0.0.1", "out1", "z9hG4bKout1"));

  // the trunk gets the INVITE with its own number in the Request-URI
  SipMessage first;
  CHECK(waitForMessage(rig, provider, [](const SipMessage& m) { return m.isRequest && m.method == "INVITE"; }, first));
  CHECK(first.requestUri == "sip:+4912345@127.0.0.1:15070");

  // the trunk challenges it: the server answers with the trunk account and the caller sees nothing
  SipMessage challenge = SipMessage::makeResponse(first, 407);
  challenge.addHeader("Proxy-Authenticate", SipDigest::buildChallenge("provider", "n1", false));
  provider.send(IPAddress(127, 0, 0, 1), 15060, challenge);

  SipMessage retry;
  CHECK(waitForMessage(rig, provider, [](const SipMessage& m) { return m.isRequest && m.method == "INVITE"; }, retry));
  CHECK(retry.topViaBranch() != first.topViaBranch());
  SipAuthorization auth;
  CHECK(SipDigest::parseAuthorization(retry.header("Proxy-Authorization"), auth));
  CHECK(auth.username == "trunk");
  CHECK(auth.response == SipDigest::computeResponse("trunk", "provider", "trunk-secret", "INVITE", auth.uri,
                                                    auth.nonce, auth.qop, auth.nc, auth.cnonce));

  // the trunk accepts: the 200 OK reaches the caller, and the 407 never did
  SipMessage ok = SipMessage::makeResponse(retry, 200);
  ok.addToTag("trunk-tag");
  ok.addHeader("Contact", "<sip:+4912345@127.0.0.1:15070>");
  provider.send(IPAddress(127, 0, 0, 1), 15060, ok);

  bool sawChallenge = false;
  SipMessage answer;
  CHECK(waitForMessage(
      rig, stranger,
      [&](const SipMessage& m) {
        if (m.isResponse() && m.statusCode == 407) sawChallenge = true;
        return m.isResponse() && m.statusCode == 200;
      },
      answer));
  CHECK(!sawChallenge);
}

#if defined(TINYSIP_HAS_AUDIOTOOLS)
#include <math.h>
#include <vector>

namespace {

// the samples of one key press: 100 ms of its two DTMF tones, then 50 ms of silence
void keyTone(char key, std::vector<int16_t>& out) {
  float low = 0, high = 0;
  switch (key) {
    case '0': low = 941; high = 1336; break;
    case '1': low = 697; high = 1209; break;
    case '#': low = 941; high = 1477; break;
    default: break;
  }
  for (int i = 0; i < 800; i++) {
    float t = i / 8000.0f;
    out.push_back((int16_t)(6000 * (sinf(2 * M_PI * low * t) + sinf(2 * M_PI * high * t))));
  }
  for (int i = 0; i < 400; i++) out.push_back(0);
}

// the caller's audio as G.711 packets, 20 ms each, one packet per step of the rig
void sendAudio(Rig& rig, WiFiUDP& udp, uint16_t serverPort, const std::vector<int16_t>& pcm, uint16_t& seq,
               uint32_t& ts, int& greetingPackets) {
  for (size_t i = 0; i < pcm.size(); i += 160) {  // the last packet is padded with silence
    uint8_t packet[SipRtp::HEADER_SIZE + 160];
    SipRtpHeader h;
    h.payloadType = 0;
    h.sequence = seq++;
    h.timestamp = ts;
    h.ssrc = 0x4242;
    ts += 160;
    size_t n = SipRtp::writeHeader(packet, h);
    for (size_t j = 0; j < 160; j++) {
      int16_t s = i + j < pcm.size() ? pcm[i + j] : 0;
      packet[n + j] = linear2ulaw(s);
    }
    if (udp.beginPacket(IPAddress(127, 0, 0, 1), serverPort)) {
      udp.write(packet, n + 160);
      udp.endPacket();
    }
    rig.step();
    // what the server sends back to the caller (the greeting) is only counted
    for (int k = 0; k < 16; k++) {
      int size = udp.parsePacket();
      if (size <= 0) break;
      uint8_t buf[256];
      size_t got = 0;
      while (udp.available() > 0 && got < sizeof(buf)) got += udp.read(buf + got, sizeof(buf) - got);
      udp.flush();
      SipRtpHeader rh;
      const uint8_t* data = nullptr;
      size_t len = 0;
      if (SipRtp::parse(buf, got, rh, data, len)) greetingPackets++;
    }
  }
}

}  // namespace

TEST_CASE(loopback_auto_reply_collects_extension_and_connects) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
  CHECK(rig.server.setExtension("alice", "101"));
  rig.server.setReceptionist("bob");
  rig.server.setTrunkNumber("+4930111");

  static int16_t greeting[4000];  // 0.5 s of a 440 Hz tone as the recording
  for (int i = 0; i < 4000; i++) greeting[i] = (int16_t)(8000 * sinf(2 * M_PI * 440 * i / 8000.0f));

  WiFiUDP udpLegA, udpLegB, udpCaller, udpProvider;
  CHECK(rig.server.setAutoAttendant(udpLegA, 15080, udpLegB, 15082, greeting, 4000));
  CHECK(udpCaller.begin(15090));
  CHECK(udpProvider.begin(15070) != 0);
  SipTransport provider;
  CHECK(provider.begin(udpProvider, 15070));
  rig.server.setTrunk(IPAddress(127, 0, 0, 1), 15070, "", "");
  String routed;
  rig.server.onRouted([&](const String&, const String&, const String& to) { routed = to; });

  // the provider calls the trunk number without an extension; the offer is G.711 PCMU at port 15090
  SipMessage invite = makeInvite("sip:+4930111@127.0.0.1", "ar1", "z9hG4bKar1");
  invite.addHeader("Content-Type", "application/sdp");
  invite.body = SipSdp::answer("127.0.0.1", 15090, 0);
  provider.send(IPAddress(127, 0, 0, 1), 15060, invite);

  SipMessage ok;
  CHECK(waitForMessage(rig, provider, [](const SipMessage& m) { return m.isResponse() && m.statusCode == 200; }, ok));
  CHECK(ok.contactUri().indexOf("tinysip-ivr") >= 0);

  // the greeting reaches the caller
  int greetingPackets = 0;
  uint32_t until = millis() + 1500;
  uint16_t seq = 0;
  uint32_t ts = 0;
  while (millis() < until && greetingPackets < 10) {
    std::vector<int16_t> silence(160, 0);
    sendAudio(rig, udpCaller, 15080, silence, seq, ts, greetingPackets);
    rig.step();
  }
  CHECK(greetingPackets >= 10);

  // the caller dials 1, 0, 1: the digits pick alice; she answers
  std::vector<int16_t> keys;
  keyTone('1', keys);
  keyTone('0', keys);
  keyTone('1', keys);
  bool answered = false;
  sendAudio(rig, udpCaller, 15080, keys, seq, ts, greetingPackets);
  CHECK(pumpUntil(rig, [&] {
    if (!answered && rig.aliceState == SipCallState::Incoming) {
      answered = true;
      rig.alice.answer();
    }
    return rig.server.autoReplyStage() == 4;
  }));
  CHECK(routed == "alice");

  // audio relays from the caller to alice
  uint32_t relayedBefore = rig.server.autoReplyRelayed();
  std::vector<int16_t> talk(160 * 5, 1000);
  sendAudio(rig, udpCaller, 15080, talk, seq, ts, greetingPackets);
  CHECK(rig.server.autoReplyRelayed() >= relayedBefore + 5);

  // the caller hangs up: the call ends and alice is told
  SipMessage bye = SipMessage::makeRequest("BYE", "sip:tinysip-ivr@127.0.0.1:15060");
  bye.prependHeader("Via", "SIP/2.0/UDP 127.0.0.1:15070;branch=z9hG4bKbye1");
  bye.addHeader("From", "<sip:+4930999@127.0.0.1>;tag=caller");
  bye.addHeader("To", ok.header("To"));
  bye.addHeader("Call-ID", "ar1");
  bye.addHeader("CSeq", "2 BYE");
  provider.send(IPAddress(127, 0, 0, 1), 15060, bye);
  CHECK(pumpUntil(rig, [&] { return rig.server.autoReplyStage() == 0; }));
  CHECK(pumpUntil(rig, [&] { return rig.aliceState == SipCallState::Idle; }));
}

TEST_CASE(loopback_auto_reply_zero_hash_goes_to_receptionist) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
  rig.server.setExtension("alice", "101");
  rig.server.setReceptionist("bob");
  rig.server.setTrunkNumber("+4930111");
  static int16_t greeting[800] = {};
  WiFiUDP udpLegA, udpLegB, udpCaller, udpProvider;
  CHECK(rig.server.setAutoAttendant(udpLegA, 15084, udpLegB, 15086, greeting, 800));
  CHECK(udpCaller.begin(15092));
  CHECK(udpProvider.begin(15071) != 0);
  SipTransport provider;
  CHECK(provider.begin(udpProvider, 15071));
  rig.server.setTrunk(IPAddress(127, 0, 0, 1), 15071, "", "");
  String routed;
  rig.server.onRouted([&](const String&, const String&, const String& to) { routed = to; });

  SipMessage invite = makeInvite("sip:+4930111@127.0.0.1", "ar2", "z9hG4bKar2");
  invite.addHeader("Content-Type", "application/sdp");
  invite.body = SipSdp::answer("127.0.0.1", 15092, 0);
  provider.send(IPAddress(127, 0, 0, 1), 15060, invite);
  CHECK(pumpUntil(rig, [&] { return rig.server.autoReplyStage() >= 1; }));

  // "0" then "#": the receptionist
  std::vector<int16_t> keys;
  keyTone('0', keys);
  keyTone('#', keys);
  uint16_t seq = 0;
  uint32_t ts = 0;
  int greetingPackets = 0;
  sendAudio(rig, udpCaller, 15084, keys, seq, ts, greetingPackets);
  bool answered = false;
  CHECK(pumpUntil(rig, [&] {
    if (!answered && rig.bobState == SipCallState::Incoming) {
      answered = true;
      rig.bob.answer();
    }
    return answered;
  }));
  CHECK(routed == "bob");
}
#endif  // TINYSIP_HAS_AUDIOTOOLS

TEST_CASE(loopback_transfer_during_call_goes_to_the_new_number) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
  rig.server.addUser("dana", "dana-secret");
  rig.server.setExtension("dana", "103");
  SipCallState danaState = SipCallState::Idle;
  rig.dana.onCallState([&](SipCallState s, const String&) { danaState = s; });
  IPAddress lo(127, 0, 0, 1);
  CHECK(rig.dana.begin(rig.udpDana, 15063, lo, 15060, "127.0.0.1", "dana", "dana-secret"));
  CHECK(pumpUntil(rig, [&] { return rig.dana.isRegistered(); }));

  // alice calls bob, bob answers
  CHECK(rig.alice.call("bob"));
  CHECK(pumpUntil(rig, [&] { return rig.bobState == SipCallState::Incoming; }));
  CHECK(rig.bob.answer());
  CHECK(pumpUntil(rig, [&] { return rig.aliceState == SipCallState::Connected; }));

  // alice sends bob to dana: bob's call with alice ends, bob calls dana
  CHECK(rig.alice.transfer("dana"));
  CHECK(pumpUntil(rig, [&] { return danaState == SipCallState::Incoming; }));
  CHECK(rig.aliceState == SipCallState::Idle);
  CHECK(rig.bobPeer.length() > 0);

  // dana answers: bob is connected to dana
  CHECK(rig.dana.answer());
  CHECK(pumpUntil(rig, [&] { return rig.bobState == SipCallState::Connected; }));
  CHECK(rig.dana.callState() == SipCallState::Connected);
  rig.bob.hangup();
  CHECK(pumpUntil(rig, [&] { return danaState == SipCallState::Idle; }));
}

TEST_CASE(client_refuses_user_names_the_server_cannot_read) {
  // an empty user name, or one with ; ? < > in it, would be 400 Bad Request at the server
  CHECK(!SipClient::isValidUserName(""));
  CHECK(!SipClient::isValidUserName("alice;x"));
  CHECK(!SipClient::isValidUserName("a?b"));
  CHECK(!SipClient::isValidUserName("<alice>"));
  CHECK(SipClient::isValidUserName("alice"));
  CHECK(SipClient::isValidUserName("Alice Smith"));
  CHECK(SipClient::isValidUserName("j.doe"));
  WiFiUDP udp;
  SipClient client;
  CHECK(!client.begin(udp, 15095, IPAddress(127, 0, 0, 1), 15060, "127.0.0.1", "alice;x", "pw"));
}

TEST_CASE(client_is_told_when_the_server_has_no_directory) {
  // a server without a user directory: every SUBSCRIBE to it gets 489 Bad Event
  WiFiUDP fakeUdp, clientUdp;
  CHECK(fakeUdp.begin(15074));
  CHECK(clientUdp.begin(15075));
  SipClient client;
  int unsupported = 0;
  client.onDirectoryUnsupported([&unsupported]() { unsupported++; });
  CHECK(client.begin(clientUdp, 15075, IPAddress(127, 0, 0, 1), 15074, "127.0.0.1", "carol", "pw"));
  CHECK(client.subscribeDirectory());

  int subscribes = 0;
  uint32_t start = millis();
  while (millis() - start < 1500) {
    client.loop();
    const int size = fakeUdp.parsePacket();
    if (size > 0) {
      uint8_t buf[1500];
      size_t total = 0;
      while (total < sizeof(buf) && fakeUdp.available() > 0) {
        total += static_cast<size_t>(fakeUdp.read(buf + total, sizeof(buf) - total));
      }
      fakeUdp.flush();
      SipMessage req;
      if (SipMessage::parse(buf, total, req) && req.method == "SUBSCRIBE") {
        subscribes++;
        const String wire = SipMessage::makeResponse(req, 489).serialize();
        fakeUdp.beginPacket(fakeUdp.remoteIP(), fakeUdp.remotePort());
        fakeUdp.write(reinterpret_cast<const uint8_t*>(wire.c_str()), wire.length());
        fakeUdp.endPacket();
      }
    }
    delay(1);
  }
  CHECK(subscribes == 1);      // asked once, not again
  CHECK(unsupported == 1);     // and the application is told
}

TEST_CASE(direct_call_between_two_phones_without_a_server) {
  // no server anywhere: alice calls bob at his address
  WiFiUDP udpA, udpB;
  CHECK(udpA.begin(15081));
  CHECK(udpB.begin(15082));
  SipClient alice, bob;
  SipCallState aliceState = SipCallState::Idle;
  SipCallState bobState = SipCallState::Idle;
  alice.onCallState([&aliceState](SipCallState s, const String&) { aliceState = s; });
  bob.onCallState([&bobState](SipCallState s, const String&) { bobState = s; });
  IPAddress lo(127, 0, 0, 1);
  CHECK(alice.beginDirect(udpA, 15081, lo, "alice"));
  CHECK(bob.beginDirect(udpB, 15082, lo, "bob"));
  CHECK(alice.isDirect());
  CHECK(!alice.call("bob"));                       // a name needs a server: refused
  CHECK(alice.call("bob@127.0.0.1:15082"));
  auto pump = [&](const std::function<bool()>& cond) {
    uint32_t start = millis();
    while (!cond()) {
      if (millis() - start > 3000) return false;
      alice.loop();
      bob.loop();
      delay(1);
    }
    return true;
  };
  CHECK(pump([&] { return bobState == SipCallState::Incoming; }));
  CHECK(bob.answer());
  CHECK(pump([&] { return aliceState == SipCallState::Connected && bobState == SipCallState::Connected; }));
  alice.hangup();
  CHECK(pump([&] { return aliceState == SipCallState::Idle && bobState == SipCallState::Idle; }));
}

TEST_CASE(loopback_options_to_the_domain_answers_200) {
  Rig rig;
  CHECK(rig.start());
  WiFiUDP udpProbe;
  SipTransport probe;
  CHECK(probe.begin(udpProbe, 15096));
  SipMessage req = SipMessage::makeRequest("OPTIONS", "sip:127.0.0.1");
  req.prependHeader("Via", "SIP/2.0/UDP 127.0.0.1:15096;branch=z9hG4bKopt1");
  req.addHeader("From", "<sip:probe@127.0.0.1>;tag=p1");
  req.addHeader("To", "<sip:127.0.0.1>");
  req.addHeader("Call-ID", "opt1@probe");
  req.addHeader("CSeq", "1 OPTIONS");
  req.addHeader("Max-Forwards", "70");
  probe.send(IPAddress(127, 0, 0, 1), 15060, req);
  SipMessage answer;
  CHECK(waitForMessage(rig, probe, [](const SipMessage& m) { return !m.isRequest && m.callId() == "opt1@probe"; },
                       answer, 2000));
  CHECK(answer.statusCode == 200);
}

