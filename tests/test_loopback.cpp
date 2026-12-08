// Integration tests: a SipServer and SipClients talking over real UDP sockets
// on the loopback interface (Arduino-Emulator WiFiUDP).

#include <stdlib.h>
#include <WiFiUdp.h>
#include <SD_MMC.h>
#include <unistd.h>

#include <functional>
#include <string>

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
  // G.722 when both phones have it (the default when it is built in), else G.711 PCMU
  CHECK(rig.alice.remoteMedia().payloadType == (TINYSIP_USE_G722 ? SipSdp::PT_G722 : SipSdp::PT_PCMU));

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

#if TINYSIP_USE_G722 && defined(TINYSIP_HAS_AUDIOTOOLS)
namespace {
// a silent microphone and a speaker that drops what it gets
class SilentMic : public Stream {
 public:
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  size_t write(uint8_t) override { return 0; }
};
class NullSpeaker : public Print {
 public:
  size_t write(uint8_t) override { return 1; }
  size_t write(const uint8_t*, size_t n) override { return n; }
};
}  // namespace

// The codec of a call: G.722 when both phones take it (the audio is then 16 kHz, and back to 8 kHz when
// the call ends), G.711 when one of them does not
TEST_CASE(call_uses_g722_when_both_phones_have_it) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
  WiFiUDP rtpAlice;
  SilentMic mic;
  NullSpeaker speaker;
  rig.alice.setRtpPort(16030);
  rig.alice.setAudio(rtpAlice, mic, speaker);
  std::vector<uint32_t> rates;
  rig.alice.onAudioFormat([&](uint32_t rate) { rates.push_back(rate); });
  CHECK(rig.alice.isG722() && rig.bob.isG722());

  CHECK(rig.alice.call("bob"));
  CHECK(pumpUntil(rig, [&] { return rig.bobState == SipCallState::Incoming; }));
  CHECK(rig.bob.answer());
  CHECK(pumpUntil(rig, [&] { return rig.aliceState == SipCallState::Connected && rig.bobState == SipCallState::Connected; }));
  CHECK(rig.alice.remoteMedia().payloadType == SipSdp::PT_G722);
  CHECK(rig.bob.remoteMedia().payloadType == SipSdp::PT_G722);
  CHECK(rig.alice.media().sampleRate() == 16000);
  CHECK(rig.alice.hangup());
  CHECK(pumpUntil(rig, [&] { return rig.aliceState == SipCallState::Idle && rig.bobState == SipCallState::Idle; }));
  CHECK(rates.size() == 2 && rates[0] == 16000 && rates[1] == 8000);

  // bob keeps to G.711: alice offers G.722 first, bob takes PCMU
  rig.bob.setG722(false);
  CHECK(rig.alice.call("bob"));
  CHECK(pumpUntil(rig, [&] { return rig.bobState == SipCallState::Incoming; }));
  CHECK(rig.bob.answer());
  CHECK(pumpUntil(rig, [&] { return rig.aliceState == SipCallState::Connected && rig.bobState == SipCallState::Connected; }));
  CHECK(rig.alice.remoteMedia().payloadType == SipSdp::PT_PCMU);
  CHECK(rig.alice.media().sampleRate() == 8000);
  CHECK(rig.alice.hangup());
  CHECK(pumpUntil(rig, [&] { return rig.aliceState == SipCallState::Idle && rig.bobState == SipCallState::Idle; }));
  CHECK(rates.size() == 4 && rates[2] == 8000);
}
#endif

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
  LoopPrint saved;
  CHECK(rig.server.saveUsers(saved));
  CHECK(saved.text.indexOf("\"carol\"") >= 0);
}

TEST_CASE(server_keeps_only_the_digest_of_the_passwords) {
  Rig rig;
  rig.server.setAuthRequired(true);
  CHECK(rig.start());
  LoopPrint saved;
  CHECK(rig.server.saveUsers(saved));
  CHECK(saved.text.indexOf("alice-secret") < 0);  // no password in the file
  CHECK(saved.text.indexOf("\"password\"") < 0);
  CHECK(saved.text.indexOf(SipDigest::computeHa1("alice", TINYSIP_REALM, "alice-secret")) >= 0);
  CHECK(saved.text.indexOf("\"realm\":\"" TINYSIP_REALM "\"") >= 0);
  CHECK(rig.server.checkPassword("alice", "alice-secret"));
  CHECK(!rig.server.checkPassword("alice", "bob-secret"));

  // a server restarted from the file: alice and bob register with their passwords
  rig.server.removeAccount("alice");
  rig.server.removeAccount("bob");
  CHECK(rig.server.loadUsers(saved.text));
  CHECK(rig.server.extensionOf("bob") == "102");
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));

  // the realm of the file must be the server's: its HA1 are for that realm
  SipServer other;
  other.setRealm("elsewhere");
  CHECK(!other.loadUsers(saved.text));
  CHECK(other.userCount() == 0);
  // a file written by hand with passwords is still read (and turned into HA1)
  CHECK(other.loadUsers("{\"users\":[{\"name\":\"carol\",\"password\":\"c\"}]}"));
  CHECK(other.checkPassword("carol", "c"));
  // an entry has a password or an ha1, not both and not an ha1 that is not 32 hex digits
  CHECK(!other.loadUsers("{\"users\":[{\"name\":\"d\",\"password\":\"p\",\"ha1\":\"0123456789abcdef0123456789abcdef\"}]}"));
  CHECK(!other.loadUsers("{\"users\":[{\"name\":\"d\",\"ha1\":\"xyz\"}]}"));
}

// Edit user on the server screen (SipServer::editAccount): the password field starts empty, since the
// server has only the digest. Left empty, the password stays: the phone still registers with it.
TEST_CASE(account_edited_without_a_password_keeps_it) {
  Rig rig;
  rig.server.setAuthRequired(true);
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));

  const uint32_t version = rig.server.userVersionNumber();
  CHECK(rig.server.editAccount("bob", "", "105"));  // a new extension, the password field empty
  CHECK(rig.server.extensionOf("bob") == "105");
  CHECK(rig.server.userVersionNumber() != version);  // the users file is saved again
  CHECK(rig.server.checkPassword("bob", "bob-secret"));
  CHECK(rig.server.editAccount("bob", "", ""));      // nothing changed
  CHECK(rig.server.extensionOf("bob") == "105");
  CHECK(!rig.server.editAccount("bob", "", "100"));  // alice's number
  CHECK(!rig.server.editAccount("nobody", "x", ""));  // only existing accounts

  // the phone registers again (a new client, as after a restart) with the old password
  bool registered = false;
  rig.eve.onRegistration([&](bool ok, int) { registered = ok; });
  CHECK(rig.eve.begin(rig.udpEve, 15063, IPAddress(127, 0, 0, 1), 15060, "127.0.0.1", "bob", "bob-secret"));
  CHECK(pumpUntil(rig, [&] { return registered; }));

  // a new password replaces the old one
  CHECK(rig.server.editAccount("bob", "bob-new", ""));
  CHECK(rig.server.checkPassword("bob", "bob-new"));
  CHECK(!rig.server.checkPassword("bob", "bob-secret"));
  CHECK(rig.server.extensionOf("bob") == "105");
}

// The digest is made with the name as the account spells it: an account created as "Carol" on the
// server does not accept a phone set to "carol" (before HA1 it did), but accepts "Carol"
TEST_CASE(phone_must_spell_the_account_name_as_the_server_does) {
  Rig rig;
  rig.server.setAuthRequired(true);
  rig.server.setSelfRegistration(true);  // "carol" must not become a second account either
  CHECK(rig.start());
  CHECK(rig.server.addUser("Carol", "carol-pass"));
  const size_t accounts = rig.server.userCount();

  CHECK(rig.eve.begin(rig.udpEve, 15063, IPAddress(127, 0, 0, 1), 15060, "127.0.0.1", "carol", "carol-pass"));
  CHECK(pumpUntil(rig, [&] { return rig.eveCode != 0; }));
  CHECK(rig.eveCode == 403);
  CHECK(!rig.eve.isRegistered());
  CHECK(rig.server.userCount() == accounts);

  CHECK(rig.dana.begin(rig.udpDana, 15064, IPAddress(127, 0, 0, 1), 15060, "127.0.0.1", "Carol", "carol-pass"));
  CHECK(pumpUntil(rig, [&] { return rig.dana.isRegistered(); }));
}

TEST_CASE(challenge_realm_is_not_the_server_address) {
  WiFiUDP udpServer, udpRaw;
  SipServer server;
  server.setAuthRequired(true);
  CHECK(server.begin(udpServer, 15060, "127.0.0.1"));
  CHECK(udpRaw.begin(15069));
  SipMessage reg = SipMessage::makeRequest("REGISTER", "sip:127.0.0.1");
  reg.addHeader("Via", "SIP/2.0/UDP 127.0.0.1:15069;branch=z9hG4bKrealm1");
  reg.addHeader("From", "<sip:alice@127.0.0.1>;tag=r1");
  reg.addHeader("To", "<sip:alice@127.0.0.1>");
  reg.addHeader("Call-ID", "realm-test");
  reg.addHeader("CSeq", "1 REGISTER");
  reg.addHeader("Contact", "<sip:alice@127.0.0.1:15069>");
  const String text = reg.serialize();
  udpRaw.beginPacket(IPAddress(127, 0, 0, 1), 15060);
  udpRaw.write(reinterpret_cast<const uint8_t*>(text.c_str()), text.length());
  udpRaw.endPacket();
  String challenge;
  for (uint32_t start = millis(); millis() - start < 2000 && challenge.length() == 0;) {
    server.loop();
    const int n = udpRaw.parsePacket();
    if (n > 0) {
      std::string buf(static_cast<size_t>(n), '\0');
      udpRaw.read(reinterpret_cast<uint8_t*>(&buf[0]), n);
      SipMessage r;
      if (SipMessage::parse(String(buf.c_str()), r)) challenge = r.header("WWW-Authenticate");
    }
    delay(1);
  }
  CHECK(challenge.indexOf("realm=\"" TINYSIP_REALM "\"") >= 0);
  udpRaw.stop();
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

// The search of the phone's GUI: the query is sent, and each poll only reads what has arrived (no
// wait), so the screen and the SIP packets are not held up while the server is searched
TEST_CASE(mdns_query_without_waiting_finds_the_server) {
  WiFiUDP udpResponder, udpSearch;
  const IPAddress local(127, 0, 0, 1);
  TinyMDNS responder(udpResponder, local);
  CHECK(responder.begin("tinysip-test2"));
  CHECK(responder.addService("tinysip-test2", "sip", "udp", 15061));
  TinyMDNS finder(udpSearch, local);
  CHECK(finder.begin("tinysip-finder-test2"));
  CHECK(finder.startQueryService("sip", "udp"));
  int found = 0;
  uint32_t longestPoll = 0, lastQuery = millis();
  const uint32_t start = millis();
  while (found == 0 && millis() - start < 5000) {
    responder.update();
    const uint32_t t = millis();
    found = finder.pollQueryService(0);
    if (millis() - t > longestPoll) longestPoll = millis() - t;
    if (millis() - lastQuery > 500) {  // repeated, as the GUI does
      finder.startQueryService("sip", "udp");
      lastQuery = millis();
    }
    delay(5);
  }
  CHECK(found > 0);
  CHECK(longestPoll < 50);
  bool ours = false;
  for (int i = 0; i < found; i++) ours = ours || (finder.instanceName(i) == "tinysip-test2._sip._udp.local" && finder.port(i) == 15061);
  CHECK(ours);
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

// A phone that starts is listed by the others at once, from its announcements: not only at their
// next query (one interval later; here a minute)
TEST_CASE(a_phone_that_starts_is_heard_from_its_announcement) {
  WiFiUDP udpA, udpB;
  ContactList listA("alice", 16);
  PhoneDiscovery alice, bob;
  alice.setInterval(60000);
  bob.setInterval(60000);
  alice.onHeard([&listA](const PhoneInfo& p) { listA.discovered(p, millis()); });
  CHECK(alice.begin(udpA, "alice", "101", IPAddress(127, 0, 0, 1), 15092));
  delay(2000);  // alice's first query is over: bob is not there yet
  CHECK(bob.begin(udpB, "bob", "102", IPAddress(127, 0, 0, 1), 15093));
  auto heard = [&listA]() {
    for (const auto& r : listA.rows()) {
      if (r.name == "bob" && r.has(kSourceDiscovery)) return true;
    }
    return false;
  };
  const uint32_t start = millis();
  while (millis() - start < 4000 && !heard()) delay(10);
  CHECK(heard());
  alice.end();
  bob.end();
}

// Two phones named "bob" (here on one host, at two ports): the one at the higher port gives way. It no
// longer announces the name, so carol lists only the other one, and it reports which phone has the name.
TEST_CASE(a_phone_name_that_is_taken_is_given_up) {
  WiFiUDP udpA, udpB, udpC;
  ContactList listC("carol", 16);
  PhoneDiscovery first, second, carol;
  carol.onHeard([&listC](const PhoneInfo& p) { listC.discovered(p, millis()); });
  CHECK(first.begin(udpA, "bob", "102", IPAddress(127, 0, 0, 1), 15094));
  CHECK(second.begin(udpB, "Bob", "103", IPAddress(127, 0, 0, 1), 15095));  // the same name, other spelling
  CHECK(carol.begin(udpC, "carol", "104", IPAddress(127, 0, 0, 1), 15096));
  PhoneInfo other;
  const uint32_t start = millis();
  while (millis() - start < 6000 && !second.nameConflict(other)) delay(10);
  CHECK(second.nameConflict(other));
  CHECK(other.port == 15094);
  CHECK(other.number == "102");
  CHECK(!first.nameConflict(other));  // the first one keeps the name
  // carol's next rounds hear only the first bob
  delay(2 * kDefaultIntervalMs + 500);
  listC.expireDiscovered(millis(), 1000);  // drops what was not heard in the last second
  delay(kDefaultIntervalMs + 500);
  bool found = false;
  for (const auto& r : listC.rows()) {
    if (r.name == "bob" || r.name == "Bob") {
      found = true;
      CHECK(r.port == 15094);
    }
  }
  CHECK(found);
  first.end();
  second.end();
  carol.end();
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

// A phone that takes calls from its contacts only: a stranger gets 403 and the phone does not ring, also
// not for the retransmissions of that INVITE; a caller the filter knows rings as usual
TEST_CASE(incoming_filter_refuses_calls_from_strangers) {
  WiFiUDP udpA, udpB;
  SipClient mallory, bob;
  SipCallState malloryState = SipCallState::Idle;
  int bobRang = 0;
  mallory.onCallState([&](SipCallState s, const String&) { malloryState = s; });
  bob.onCallState([&](SipCallState s, const String&) {
    if (s == SipCallState::Incoming) bobRang++;
  });
  IPAddress lo(127, 0, 0, 1);
  CHECK(mallory.beginDirect(udpA, 15083, lo, "mallory"));
  CHECK(bob.beginDirect(udpB, 15084, lo, "bob"));
  bob.setIncomingFilter([](const String& caller, IPAddress) { return caller == "alice"; });
  auto pump = [&](uint32_t ms) {
    for (uint32_t start = millis(); millis() - start < ms;) {
      mallory.loop();
      bob.loop();
      delay(1);
    }
  };
  CHECK(mallory.call("bob@127.0.0.1:15084"));
  pump(1500);  // the INVITE and its retransmissions
  CHECK(bobRang == 0);
  CHECK(malloryState == SipCallState::Idle);  // the call failed at once (403)

  // alice is known: her call rings
  WiFiUDP udpC;
  SipClient alice;
  CHECK(alice.beginDirect(udpC, 15085, lo, "alice"));
  CHECK(alice.call("bob@127.0.0.1:15084"));
  for (uint32_t start = millis(); millis() - start < 2000 && bobRang == 0;) {
    alice.loop();
    bob.loop();
    delay(1);
  }
  CHECK(bobRang == 1);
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


// The password goes over the wire only when the server asks for it (self-registration of an unknown
// account): not with the REGISTER of an account, and only once.
TEST_CASE(self_registration_password_only_when_asked) {
  WiFiUDP udpServer, udpClient;
  CHECK(udpServer.begin(15360));
  SipClient client;
  int failedCode = 0;
  client.onRegistration([&](bool ok, int code) {
    if (!ok) failedCode = code;
  });
  client.setSelfRegistration(true);
  CHECK(client.begin(udpClient, 15361, IPAddress(127, 0, 0, 1), 15360, "127.0.0.1", "carol", "carol-pass"));

  // the next REGISTER that reaches the raw server (false after the time is over)
  auto nextRegister = [&](SipMessage& req, uint32_t timeoutMs) {
    const uint32_t start = millis();
    while (millis() - start < timeoutMs) {
      client.loop();
      if (int n = udpServer.parsePacket()) {
        std::string text(static_cast<size_t>(n), '\0');
        udpServer.read(reinterpret_cast<uint8_t*>(&text[0]), n);
        if (SipMessage::parse(String(text.c_str()), req) && req.method == "REGISTER") return true;
      }
      delay(1);
    }
    return false;
  };
  auto answer = [&](const SipMessage& req, int code, bool offer) {
    SipMessage r = SipMessage::makeResponse(req, code);
    if (offer) r.addHeader("X-TinySIP-Self-Registration", "on");
    const String text = r.serialize();
    udpServer.beginPacket(IPAddress(127, 0, 0, 1), 15361);
    udpServer.write(reinterpret_cast<const uint8_t*>(text.c_str()), text.length());
    udpServer.endPacket();
  };

  SipMessage req;
  CHECK(nextRegister(req, 2000));
  CHECK(req.header("X-TinySIP-Password").length() == 0);  // not with the first REGISTER
  answer(req, 403, true);                                 // unknown account, self-registration offered
  CHECK(nextRegister(req, 2000));
  CHECK_STR(req.header("X-TinySIP-Password"), "carol-pass");  // now, once
  answer(req, 403, false);                                     // refused anyway
  CHECK(!nextRegister(req, 300));                              // no third attempt
  for (int i = 0; i < 20 && failedCode == 0; i++) {
    client.loop();
    delay(1);
  }
  CHECK(failedCode == 403);
  client.end();
}

// A 401 that arrives twice for the first REGISTER (the server answered a retransmission too) must
// not end the registration with "failed (401)": the REGISTER with the credentials is on its way.
TEST_CASE(repeated_401_does_not_fail_the_registration) {
  WiFiUDP udpServer, udpClient;
  CHECK(udpServer.begin(15370));
  SipClient client;
  std::vector<int> results;  // the codes reported by onRegistration (200 = registered)
  client.onRegistration([&](bool ok, int code) { results.push_back(ok ? 200 : code); });
  client.setSelfRegistration(false);
  CHECK(client.begin(udpClient, 15371, IPAddress(127, 0, 0, 1), 15370, "127.0.0.1", "alice", "alice-secret"));

  auto nextRegister = [&](SipMessage& req) {
    const uint32_t start = millis();
    while (millis() - start < 2000) {
      client.loop();
      if (int n = udpServer.parsePacket()) {
        std::string text(static_cast<size_t>(n), '\0');
        udpServer.read(reinterpret_cast<uint8_t*>(&text[0]), n);
        if (SipMessage::parse(String(text.c_str()), req) && req.method == "REGISTER") return true;
      }
      delay(1);
    }
    return false;
  };
  auto answer = [&](const SipMessage& req, int code) {
    SipMessage r = SipMessage::makeResponse(req, code);
    if (code == 401) {
      r.addHeader("WWW-Authenticate",
                  "Digest realm=\"127.0.0.1\", nonce=\"00000001abcdefabcdefabcdefabcdef\", algorithm=MD5, qop=\"auth\"");
    }
    const String text = r.serialize();
    udpServer.beginPacket(IPAddress(127, 0, 0, 1), 15371);
    udpServer.write(reinterpret_cast<const uint8_t*>(text.c_str()), text.length());
    udpServer.endPacket();
  };

  SipMessage first, second;
  CHECK(nextRegister(first));
  answer(first, 401);
  answer(first, 401);  // the same answer again
  CHECK(nextRegister(second));
  CHECK(second.header("Authorization").length() > 0);
  for (int i = 0; i < 20; i++) {  // the repeated 401 is read meanwhile
    client.loop();
    delay(1);
  }
  answer(second, 200);
  for (int i = 0; i < 50 && results.empty(); i++) {
    client.loop();
    delay(1);
  }
  CHECK(results.size() == 1);
  CHECK(!results.empty() && results[0] == 200);  // no failure before
  CHECK(client.isRegistered());
  client.end();
}

namespace {

// A raw SIP endpoint for the retransmission tests: sends requests as given and collects what arrives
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

}  // namespace

// A retransmitted REGISTER gets the answer of the first copy again (the same 401 and nonce), so the
// phone does not see a second, different challenge
TEST_CASE(server_answers_a_retransmitted_register_with_the_same_401) {
  WiFiUDP udpServer;
  SipServer server;
  CHECK(server.begin(udpServer, 15380, "127.0.0.1"));
  server.setAuthRequired(true);
  server.addUser("alice", "alice-secret");
  RawEndpoint phone, other;
  CHECK(phone.begin(15381));
  CHECK(other.begin(15382));

  SipMessage reg = phone.request("REGISTER", "sip:127.0.0.1", "z9hG4bKreg1", "reg1@raw");
  reg.setHeader("From", "<sip:alice@127.0.0.1>;tag=r1");
  phone.send(reg, 15380);
  runFor(server, phone, other, 100);
  phone.send(reg, 15380);  // the retransmission
  runFor(server, phone, other, 100);
  CHECK(phone.inbox.size() == 2);
  if (phone.inbox.size() == 2) {
    CHECK(phone.inbox[0].statusCode == 401);
    CHECK_STR(phone.inbox[1].header("WWW-Authenticate"), phone.inbox[0].header("WWW-Authenticate"));
  }
  server.end();
}

// A retransmitted BYE is forwarded on the branch of the first copy while it has no answer, and gets
// the callee's answer from the server once it has one (the callee does not see it again)
TEST_CASE(server_absorbs_a_retransmitted_bye) {
  WiFiUDP udpServer;
  SipServer server;
  CHECK(server.begin(udpServer, 15385, "127.0.0.1"));  // no authentication: raw REGISTER
  RawEndpoint caller, callee;
  CHECK(caller.begin(15386));
  CHECK(callee.begin(15387));

  SipMessage reg = callee.request("REGISTER", "sip:127.0.0.1", "z9hG4bKreg2", "reg2@raw");
  reg.setHeader("From", "<sip:bob@127.0.0.1>;tag=r2");
  callee.send(reg, 15385);
  runFor(server, caller, callee, 100);
  CHECK(callee.count([](const SipMessage& m) { return m.statusCode == 200; }) == 1);
  callee.inbox.clear();

  const SipMessage bye = caller.request("BYE", "sip:bob@127.0.0.1", "z9hG4bKbye1", "call1@raw");
  auto isBye = [](const SipMessage& m) { return m.isRequest && m.method == "BYE"; };
  caller.send(bye, 15385);
  runFor(server, caller, callee, 100);
  caller.send(bye, 15385);  // no answer yet: forwarded again
  runFor(server, caller, callee, 100);
  CHECK(callee.count(isBye) == 2);
  if (callee.count(isBye) == 2) {
    CHECK_STR(callee.inbox[0].topViaBranch(), callee.inbox[1].topViaBranch());  // the same transaction
    callee.t.send(IPAddress(127, 0, 0, 1), 15385, SipMessage::makeResponse(callee.inbox[0], 200));
  }
  runFor(server, caller, callee, 100);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 200; }) == 1);

  caller.send(bye, 15385);  // answered: the server sends the 200 again, the callee sees nothing
  runFor(server, caller, callee, 100);
  CHECK(callee.count(isBye) == 2);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 200; }) == 2);
  server.end();
}

namespace {
// registers bob (raw, no authentication) at the server on port serverPort
void registerRawBob(SipServer& server, RawEndpoint& caller, RawEndpoint& callee, uint16_t serverPort) {
  SipMessage reg = callee.request("REGISTER", "sip:127.0.0.1", "z9hG4bKregI" + String(serverPort), "regI@raw");
  reg.setHeader("From", "<sip:bob@127.0.0.1>;tag=rI");
  callee.send(reg, serverPort);
  runFor(server, caller, callee, 100);
  callee.inbox.clear();
}
bool isInviteRequest(const SipMessage& m) { return m.isRequest && m.method == "INVITE"; }
bool isLongRun() { return getenv("TINYSIP_LONG_TESTS") != nullptr; }
}  // namespace

// The caller stops retransmitting its INVITE when the server's 100 Trying arrives: the server sends the
// INVITE again itself (T1, 2*T1, ...) until the callee answers, so a lost INVITE does not lose the call
TEST_CASE(server_retransmits_a_forwarded_invite_until_the_callee_answers) {
  WiFiUDP udpServer;
  SipServer server;
  CHECK(server.begin(udpServer, 15390, "127.0.0.1"));
  RawEndpoint caller, callee;
  CHECK(caller.begin(15391));
  CHECK(callee.begin(15392));
  registerRawBob(server, caller, callee, 15390);

  caller.send(caller.request("INVITE", "sip:bob@127.0.0.1", "z9hG4bKinv1", "inv1@raw"), 15390);
  runFor(server, caller, callee, TINYSIP_T1_MS * 3 + 300);  // sent at 0, T1 and 3*T1
  CHECK(callee.count(isInviteRequest) == 3);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 100; }) == 1);
  if (callee.inbox.size() >= 2) CHECK_STR(callee.inbox[0].topViaBranch(), callee.inbox[1].topViaBranch());

  // the callee rings: no more copies
  SipMessage ringing = SipMessage::makeResponse(callee.inbox[0], 180);
  ringing.addToTag("callee1");
  callee.t.send(IPAddress(127, 0, 0, 1), 15390, ringing);
  const int copies = callee.count(isInviteRequest);
  runFor(server, caller, callee, TINYSIP_T1_MS * 5);
  CHECK(callee.count(isInviteRequest) == copies);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 180; }) == 1);
  server.end();
}

// Slow (TINYSIP_LONG_TESTS=1): a callee that never answers: the caller gets 408 after 64*T1
TEST_CASE(server_ends_an_unanswered_invite_with_408) {
  if (!isLongRun()) return;
  WiFiUDP udpServer;
  SipServer server;
  CHECK(server.begin(udpServer, 15393, "127.0.0.1"));
  RawEndpoint caller, callee;
  CHECK(caller.begin(15394));
  CHECK(callee.begin(15395));
  registerRawBob(server, caller, callee, 15393);
  caller.send(caller.request("INVITE", "sip:bob@127.0.0.1", "z9hG4bKinv2", "inv2@raw"), 15393);
  runFor(server, caller, callee, TINYSIP_TRANSACTION_TIMEOUT_MS + 1000);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 408; }) == 1);
  CHECK(callee.count(isInviteRequest) >= 6);  // 0, T1, 3, 7, 15, 31 * T1
  server.end();
}

// Slow (TINYSIP_LONG_TESTS=1): a call that rings longer than 64*T1 can still be answered: the server
// keeps the INVITE transaction open after the 180 (Timer C) and passes the 200 OK on
TEST_CASE(a_call_answered_after_long_ringing_reaches_the_caller) {
  if (!isLongRun()) return;
  WiFiUDP udpServer;
  SipServer server;
  CHECK(server.begin(udpServer, 15396, "127.0.0.1"));
  RawEndpoint caller, callee;
  CHECK(caller.begin(15397));
  CHECK(callee.begin(15398));
  registerRawBob(server, caller, callee, 15396);
  caller.send(caller.request("INVITE", "sip:bob@127.0.0.1", "z9hG4bKinv3", "inv3@raw"), 15396);
  runFor(server, caller, callee, 200);
  CHECK(callee.count(isInviteRequest) == 1);
  SipMessage ringing = SipMessage::makeResponse(callee.inbox[0], 180);
  ringing.addToTag("callee3");
  callee.t.send(IPAddress(127, 0, 0, 1), 15396, ringing);
  runFor(server, caller, callee, TINYSIP_TRANSACTION_TIMEOUT_MS + 2000);  // rings longer than 64*T1
  SipMessage ok = SipMessage::makeResponse(callee.inbox[0], 200);
  ok.addToTag("callee3");
  callee.t.send(IPAddress(127, 0, 0, 1), 15396, ok);
  runFor(server, caller, callee, 200);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 200; }) == 1);
  CHECK(caller.count([](const SipMessage& m) { return m.statusCode == 408; }) == 0);
  server.end();
}

// Text messages (MESSAGE, RFC 3428) through the server, by name and by number, and the answer to "from"
TEST_CASE(text_message_through_the_server) {
  Rig rig;
  rig.server.setAuthRequired(true);
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
  std::vector<std::pair<String, String>> atBob, atAlice;
  std::vector<int> results;
  rig.bob.onMessage([&](const String& from, const String& text) { atBob.push_back({from, text}); });
  rig.alice.onMessage([&](const String& from, const String& text) { atAlice.push_back({from, text}); });
  rig.alice.onMessageResult([&](const String&, int code) { results.push_back(code); });

  CHECK(rig.alice.sendMessage("bob", "Hello Bob, äöü"));
  CHECK(pumpUntil(rig, [&] { return atBob.size() == 1 && results.size() == 1; }));
  if (atBob.size() == 1) {
    CHECK_STR(atBob[0].first, String("alice"));
    CHECK_STR(atBob[0].second, String("Hello Bob, äöü"));
    CHECK(rig.bob.sendMessage(atBob[0].first, "Hi Alice"));  // the answer goes to "from"
  }
  CHECK(pumpUntil(rig, [&] { return atAlice.size() == 1; }));
  if (atAlice.size() == 1) CHECK_STR(atAlice[0].second, String("Hi Alice"));
  CHECK(results.size() == 1 && results[0] == 200);

  CHECK(rig.alice.sendMessage("102", "by number"));  // bob's extension
  CHECK(pumpUntil(rig, [&] { return atBob.size() == 2 && results.size() == 2; }));
  if (atBob.size() == 2) CHECK_STR(atBob[1].second, String("by number"));
  CHECK(rig.aliceState == SipCallState::Idle);  // no call, no dialog
}

// A message for a user of the server that is not registered is stored (202), an unknown user gets 404
TEST_CASE(text_message_to_an_offline_or_unknown_user) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
  CHECK(rig.server.addUser("carol", "carol-pass"));  // never registers
  std::vector<std::pair<String, int>> results;
  rig.alice.onMessageResult([&](const String& target, int code) { results.push_back({target, code}); });
  CHECK(rig.alice.sendMessage("carol", "are you there?"));
  CHECK(rig.alice.sendMessage("nobody", "hello?"));
  CHECK(pumpUntil(rig, [&] { return results.size() == 2; }));
  for (const auto& r : results) {
    if (r.first == "carol") CHECK(r.second == 202);  // stored: delivered when carol registers
    if (r.first == "nobody") CHECK(r.second == 404);
  }
  CHECK(!rig.alice.sendMessage("bob", ""));                                         // no text
  CHECK(!rig.alice.sendMessage("bob", String(std::string(TINYSIP_MAX_TEXT_BYTES + 1, 'x').c_str())));  // too long
  rig.bob.onMessage([](const String&, const String&) {});  // without a handler bob answers 405
  CHECK(rig.alice.sendMessage("bob", String(std::string(TINYSIP_MAX_TEXT_BYTES, 'x').c_str())));
  bool delivered = false;
  rig.alice.onMessageResult([&](const String&, int code) { delivered = code == 200; });
  CHECK(pumpUntil(rig, [&] { return delivered; }));  // the longest text fits one datagram
}

// Messages for a user that is offline are kept by the server and delivered, with the sender's name,
// when the user registers; then the store is empty
TEST_CASE(stored_messages_are_delivered_when_the_user_registers) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
  CHECK(rig.server.addUser("carol", "carol-pass"));
  int stored = 0;
  rig.alice.onMessageResult([&](const String&, int code) { stored += code == 202 ? 1 : 0; });
  CHECK(rig.alice.sendMessage("carol", "first"));
  CHECK(rig.alice.sendMessage("carol", "second"));
  CHECK(pumpUntil(rig, [&] { return stored == 2; }));
  CHECK(rig.server.storedMessageCount() == 2);

  std::vector<std::pair<String, String>> atCarol;
  rig.eve.onMessage([&](const String& from, const String& text) { atCarol.push_back({from, text}); });
  CHECK(rig.eve.begin(rig.udpEve, 15063, IPAddress(127, 0, 0, 1), 15060, "127.0.0.1", "carol", "carol-pass"));
  CHECK(pumpUntil(rig, [&] { return atCarol.size() == 2 && rig.server.storedMessageCount() == 0; }));
  CHECK(atCarol.size() == 2);
  bool first = false, second = false;
  for (const auto& m : atCarol) {
    CHECK_STR(m.first, String("alice"));  // the answer goes to alice, through the server
    first = first || m.second == "first";
    second = second || m.second == "second";
  }
  CHECK(first && second);
  CHECK(rig.server.storedMessageCount() == 0);
  pumpUntil(rig, [] { return false; }, 300);  // no second delivery
  CHECK(atCarol.size() == 2);
}

// The stored messages are kept in a JSON file (SipFileMessageStore): a second store on the same file
// (the server restarted) has them, and they are delivered when the user registers
TEST_CASE(stored_messages_survive_a_restart_of_the_server) {
  char dir[] = "/tmp/tinysip-messagesXXXXXX";
  CHECK(mkdtemp(dir) != nullptr);
  SDMMCFS fs;
  fs.setRoot(dir);
  {
    SipFileMessageStore<SDMMCFS> before(fs, "/messages.json");
    CHECK(before.begin());  // no file yet: empty
    Rig rig;
    rig.server.setMessageStore(before);
    CHECK(rig.start());
    CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
    CHECK(rig.server.addUser("carol", "carol-pass"));
    int stored = 0;
    rig.alice.onMessageResult([&](const String&, int code) { stored += code == 202 ? 1 : 0; });
    CHECK(rig.alice.sendMessage("carol", "first \"quoted\"\nline"));
    CHECK(pumpUntil(rig, [&] { return stored == 1; }));
    CHECK(rig.alice.sendMessage("carol", String(std::string(TINYSIP_MAX_TEXT_BYTES, 'x').c_str())));
    CHECK(pumpUntil(rig, [&] { return stored == 2; }));
    CHECK(rig.server.storedMessageCount() == 2);
  }
  // the restart: a new server and a new store on the same file
  SipFileMessageStore<SDMMCFS> after(fs, "/messages.json");
  CHECK(after.begin());
  CHECK(after.count() == 2);
  SipStoredMessage m;
  CHECK(after.next("Carol", 0, m));  // case is ignored
  CHECK_STR(m.text, String("first \"quoted\"\nline"));
  CHECK(!after.next("bob", 0, m));
  Rig rig;
  rig.server.setMessageStore(after);
  CHECK(rig.start());
  CHECK(rig.server.addUser("carol", "carol-pass"));
  CHECK(rig.server.storedMessageCount() == 2);
  std::vector<std::pair<String, String>> atCarol;
  rig.eve.onMessage([&](const String& from, const String& text) { atCarol.push_back({from, text}); });
  CHECK(rig.eve.begin(rig.udpEve, 15063, IPAddress(127, 0, 0, 1), 15060, "127.0.0.1", "carol", "carol-pass"));
  CHECK(pumpUntil(rig, [&] { return atCarol.size() == 2 && rig.server.storedMessageCount() == 0; }));
  if (atCarol.size() == 2) {  // in the order they came
    CHECK_STR(atCarol[0].first, String("alice"));
    CHECK_STR(atCarol[0].second, String("first \"quoted\"\nline"));
    CHECK(atCarol[1].second.length() == TINYSIP_MAX_TEXT_BYTES);
  }
  SipFileMessageStore<SDMMCFS> empty(fs, "/messages.json");
  CHECK(empty.begin() && empty.count() == 0);

  // a file that is not a messages file is kept as it is, and nothing is added to it
  File bad = fs.open("/bad.json", "w");
  bad.print("{\"messages\":[{\"user\":");
  bad.close();
  SipFileMessageStore<SDMMCFS> broken(fs, "/bad.json");
  CHECK(!broken.begin());
  CHECK(!broken.add("carol", "<sip:alice@x>", "hi"));
  fs.remove("/messages.json");
  fs.remove("/bad.json");
  rmdir(dir);
}

// The file store: ids, removal of one message and of a user's messages, and its limit
TEST_CASE(file_message_store_adds_and_removes) {
  char dir[] = "/tmp/tinysip-messagesXXXXXX";
  CHECK(mkdtemp(dir) != nullptr);
  SDMMCFS fs;
  fs.setRoot(dir);
  SipFileMessageStore<SDMMCFS> store(fs, "/m.json", 3);
  CHECK(store.begin());
  CHECK(store.add("carol", "<sip:alice@x>", "one"));
  CHECK(store.add("dave", "<sip:alice@x>", "two"));
  CHECK(store.add("carol", "<sip:bob@x>", "three"));
  CHECK(!store.add("carol", "<sip:bob@x>", "four"));  // full
  SipStoredMessage m;
  CHECK(store.next("carol", 0, m) && m.text == "one");
  const uint32_t first = m.id;
  CHECK(store.next("carol", first, m) && m.text == "three");
  CHECK(!store.next("carol", m.id, m));
  CHECK(store.remove(first));
  CHECK(!store.remove(first));
  CHECK(store.count() == 2);
  CHECK(store.removeUser("CAROL") == 1);
  CHECK(store.count() == 1);
  CHECK(store.add("erin", "<sip:alice@x>", "five"));
  CHECK(store.next("erin", 0, m) && m.id > first);  // ids are not used again
  fs.remove("/m.json");
  rmdir(dir);
}

// The store: a retransmitted MESSAGE (its 202 was lost) is stored once and gets the same 202; a full
// store answers 480; deleting the account drops its messages
TEST_CASE(message_store_keeps_each_message_once_and_has_a_limit) {
  WiFiUDP udpServer;
  SipServer server;
  CHECK(server.begin(udpServer, 15400, "127.0.0.1"));
  CHECK(server.addUser("carol", "carol-pass"));
  RawEndpoint sender, other;
  CHECK(sender.begin(15401));
  CHECK(other.begin(15402));
  auto message = [&](int n) {
    SipMessage m = sender.request("MESSAGE", "sip:carol@127.0.0.1", "z9hG4bKstore" + String(n), "store" + String(n) + "@raw");
    m.removeHeader("Contact");
    m.addHeader("Content-Type", "text/plain");
    m.body = "text " + String(n);
    return m;
  };
  auto codes = [&](int code) { return sender.count([code](const SipMessage& m) { return m.statusCode == code; }); };
  const SipMessage first = message(0);
  sender.send(first, 15400);
  runFor(server, sender, other, 100);
  sender.send(first, 15400);  // the retransmission
  runFor(server, sender, other, 100);
  CHECK(server.storedMessageCount() == 1);
  CHECK(codes(202) == 2);

  for (int n = 1; n < TINYSIP_MAX_STORED_MESSAGES; n++) sender.send(message(n), 15400);
  runFor(server, sender, other, 200);
  CHECK(server.storedMessageCount() == TINYSIP_MAX_STORED_MESSAGES);
  sender.send(message(TINYSIP_MAX_STORED_MESSAGES), 15400);  // one more: the store is full
  runFor(server, sender, other, 100);
  CHECK(codes(480) == 1);

  CHECK(server.removeAccount("carol"));
  CHECK(server.storedMessageCount() == 0);
  server.end();
}

// A phone that answers a delivery with a temporary error (480) gets the message again at its next
// registration; a final answer ends it
TEST_CASE(stored_message_refused_for_now_is_delivered_again) {
  WiFiUDP udpServer;
  SipServer server;
  CHECK(server.begin(udpServer, 15405, "127.0.0.1"));
  CHECK(server.addUser("carol", "carol-pass"));
  RawEndpoint sender, carol;
  CHECK(sender.begin(15406));
  CHECK(carol.begin(15407));
  SipMessage m = sender.request("MESSAGE", "sip:carol@127.0.0.1", "z9hG4bKagain", "again@raw");
  m.removeHeader("Contact");
  m.addHeader("Content-Type", "text/plain");
  m.body = "later";
  sender.send(m, 15405);
  runFor(server, sender, carol, 100);
  CHECK(server.storedMessageCount() == 1);

  auto registerCarol = [&](int n) {
    SipMessage reg = carol.request("REGISTER", "sip:127.0.0.1", "z9hG4bKcreg" + String(n), "creg@raw");
    reg.setHeader("From", "<sip:carol@127.0.0.1>;tag=c1");
    reg.setHeader("CSeq", String(n) + " REGISTER");
    carol.send(reg, 15405);
    runFor(server, sender, carol, 150);
  };
  auto deliveries = [&]() { return carol.count([](const SipMessage& x) { return x.isRequest && x.method == "MESSAGE"; }); };
  registerCarol(1);
  CHECK(deliveries() == 1);
  for (const auto& x : carol.inbox) {
    if (x.isRequest && x.method == "MESSAGE") {
      CHECK_STR(x.body, String("later"));
      CHECK(x.fromUri().indexOf("raw15406") >= 0);  // the sender, as it wrote itself
      carol.t.send(IPAddress(127, 0, 0, 1), 15405, SipMessage::makeResponse(x, 480));  // not now
    }
  }
  runFor(server, sender, carol, 100);
  CHECK(server.storedMessageCount() == 1);  // kept
  carol.inbox.clear();
  registerCarol(2);  // the next registration: delivered again
  CHECK(deliveries() == 1);
  for (const auto& x : carol.inbox) {
    if (x.isRequest && x.method == "MESSAGE") carol.t.send(IPAddress(127, 0, 0, 1), 15405, SipMessage::makeResponse(x, 200));
  }
  runFor(server, sender, carol, 100);
  CHECK(server.storedMessageCount() == 0);
  server.end();
}

// Without a server: "user@address:port", and the answer goes back to the sender's address
TEST_CASE(text_message_between_phones_without_a_server) {
  WiFiUDP udpA, udpB;
  SipClient alice, bob;
  IPAddress lo(127, 0, 0, 1);
  CHECK(alice.beginDirect(udpA, 15086, lo, "alice"));
  CHECK(bob.beginDirect(udpB, 15087, lo, "bob"));
  String bobFrom, bobText, aliceText;
  int result = 0;
  bob.onMessage([&](const String& from, const String& text) {
    bobFrom = from;
    bobText = text;
  });
  alice.onMessage([&](const String&, const String& text) { aliceText = text; });
  alice.onMessageResult([&](const String&, int code) { result = code; });
  CHECK(!alice.sendMessage("bob", "needs an address"));
  CHECK(alice.sendMessage("bob@127.0.0.1:15087", "direct"));
  auto pump = [&](const std::function<bool()>& cond) {
    for (uint32_t start = millis(); millis() - start < 3000;) {
      if (cond()) return true;
      alice.loop();
      bob.loop();
      delay(1);
    }
    return cond();
  };
  CHECK(pump([&] { return bobText.length() > 0 && result != 0; }));
  CHECK_STR(bobText, String("direct"));
  CHECK_STR(bobFrom, String("alice@127.0.0.1:15086"));
  CHECK(result == 200);
  CHECK(bob.sendMessage(bobFrom, "answer"));
  CHECK(pump([&] { return aliceText.length() > 0; }));
  CHECK_STR(aliceText, String("answer"));
}

// A retransmitted MESSAGE (its 200 OK was lost) is answered again but delivered once; a body that is
// not text/plain gets 415
TEST_CASE(repeated_text_message_is_delivered_once) {
  WiFiUDP udpB;
  SipClient bob;
  CHECK(bob.beginDirect(udpB, 15088, IPAddress(127, 0, 0, 1), "bob"));
  int delivered = 0;
  bob.onMessage([&](const String&, const String&) { delivered++; });
  RawEndpoint sender;
  CHECK(sender.begin(15089));
  SipMessage msg = sender.request("MESSAGE", "sip:bob@127.0.0.1:15088", "z9hG4bKmsg1", "msg1@raw");
  msg.removeHeader("Contact");
  msg.addHeader("Content-Type", "text/plain");
  msg.body = "once";
  auto pump = [&](uint32_t ms) {
    for (uint32_t start = millis(); millis() - start < ms;) {
      bob.loop();
      sender.poll();
      delay(1);
    }
  };
  sender.send(msg, 15088);
  pump(100);
  sender.send(msg, 15088);
  pump(100);
  CHECK(delivered == 1);
  CHECK(sender.count([](const SipMessage& m) { return m.statusCode == 200; }) == 2);

  SipMessage html = sender.request("MESSAGE", "sip:bob@127.0.0.1:15088", "z9hG4bKmsg2", "msg2@raw");
  html.addHeader("Content-Type", "text/html");
  html.body = "<b>no</b>";
  sender.send(html, 15088);
  pump(100);
  CHECK(delivered == 1);
  CHECK(sender.count([](const SipMessage& m) { return m.statusCode == 415; }) == 1);
  bob.end();
}

// Slow (TINYSIP_LONG_TESTS=1): nobody answers: the result is 408 after 64*T1
TEST_CASE(text_message_without_an_answer_times_out) {
  if (!isLongRun()) return;
  WiFiUDP udpA;
  SipClient alice;
  CHECK(alice.beginDirect(udpA, 15076, IPAddress(127, 0, 0, 1), "alice"));
  int result = 0;
  alice.onMessageResult([&](const String&, int code) { result = code; });
  CHECK(alice.sendMessage("bob@127.0.0.1:15077", "anyone?"));  // nobody listens there
  for (uint32_t start = millis(); millis() - start < TINYSIP_TRANSACTION_TIMEOUT_MS + 2000 && result == 0;) {
    alice.loop();
    delay(5);
  }
  CHECK(result == 408);
}

// Slow (TINYSIP_LONG_TESTS=1): a server that never answers the REGISTER: the registration fails with 408
// (the timeout was checked only with the next retransmission, after the entry was freed: never reported)
TEST_CASE(register_without_an_answer_is_reported) {
  if (!isLongRun()) return;
  WiFiUDP udpA;
  SipClient alice;
  int code = 0;
  alice.onRegistration([&](bool ok, int c) {
    if (!ok) code = c;
  });
  CHECK(alice.begin(udpA, 15078, IPAddress(127, 0, 0, 1), 15079, "127.0.0.1", "alice", "secret"));  // no server there
  for (uint32_t start = millis(); millis() - start < TINYSIP_TRANSACTION_TIMEOUT_MS + 2000 && code == 0;) {
    alice.loop();
    delay(5);
  }
  CHECK(code == 408);
}

// A REFER moves a call: the server takes it only from a phone registered at the sender's address,
// and the phone only from the other party of its call (Call-ID and tags of the dialog)
TEST_CASE(refer_from_a_stranger_does_not_transfer_the_call) {
  Rig rig;
  CHECK(rig.start());
  CHECK(pumpUntil(rig, [&] { return rig.aliceRegistered && rig.bobRegistered; }));
  CHECK(rig.alice.call("bob"));
  CHECK(pumpUntil(rig, [&] { return rig.bobState == SipCallState::Incoming; }));
  CHECK(rig.bob.answer());
  CHECK(pumpUntil(rig, [&] { return rig.aliceState == SipCallState::Connected; }));

  WiFiUDP udpStranger;
  SipTransport stranger;
  CHECK(stranger.begin(udpStranger, 15097));
  auto refer = [&](const String& uri, const String& callId, const char* branch) {
    SipMessage req = SipMessage::makeRequest("REFER", uri);
    req.prependHeader("Via", String("SIP/2.0/UDP 127.0.0.1:15097;branch=") + branch);
    req.addHeader("From", "<sip:alice@127.0.0.1>;tag=forged");  // pretends to be alice
    req.addHeader("To", "<sip:bob@127.0.0.1>;tag=guess");
    req.addHeader("Call-ID", callId);
    req.addHeader("CSeq", "9 REFER");
    req.addHeader("Max-Forwards", "70");
    req.addHeader("Refer-To", "<sip:eve@127.0.0.1>");
    return req;
  };
  SipMessage answer;
  // through the server: refused, the stranger is not alice's registration
  stranger.send(IPAddress(127, 0, 0, 1), 15060, refer("sip:bob@127.0.0.1", "any@x", "z9hG4bKrefer1"));
  CHECK(waitForMessage(rig, stranger, [](const SipMessage& m) { return !m.isRequest; }, answer, 2000));
  CHECK(answer.statusCode == 403);
  // straight to bob's phone: not a request of bob's call
  // the right Call-ID, but not the tags of the dialog
  stranger.send(IPAddress(127, 0, 0, 1), 15062, refer("sip:bob@127.0.0.1:15062", rig.bob.callId(), "z9hG4bKrefer2"));
  CHECK(waitForMessage(rig, stranger, [](const SipMessage& m) { return !m.isRequest; }, answer, 2000));
  CHECK(answer.statusCode == 481);
  CHECK(rig.bobState == SipCallState::Connected);
  CHECK(rig.aliceState == SipCallState::Connected);

  // the real transfer still works (alice's REFER, through the server)
  CHECK(rig.alice.transfer("100"));  // bob calls alice back: the transfer was taken
  CHECK(pumpUntil(rig, [&] { return rig.aliceState == SipCallState::Incoming; }));
  rig.bob.hangup();
  for (int i = 0; i < 50; i++) rig.step();
}

namespace {
// Sends a SUBSCRIBE from udp (as user, with callId) to the server and returns the code of its answer
int rawSubscribe(SipServer& server, WiFiUDP& udp, uint16_t localPort, const char* user, const char* callId,
                 const char* target, const char* event) {
  String req = String("SUBSCRIBE sip:") + target + "@127.0.0.1 SIP/2.0\r\n" +
               "Via: SIP/2.0/UDP 127.0.0.1:" + String(localPort) + ";branch=z9hG4bK" + callId + "\r\n" +
               "From: <sip:" + user + "@127.0.0.1>;tag=t" + callId + "\r\n" + "To: <sip:" + target +
               "@127.0.0.1>\r\n" + "Call-ID: " + callId + "\r\n" + "CSeq: 1 SUBSCRIBE\r\n" +
               "Contact: <sip:" + user + "@127.0.0.1:" + String(localPort) + ">\r\n" + "Event: " + event + "\r\n" +
               "Expires: 3600\r\n" + "Content-Length: 0\r\n\r\n";
  udp.beginPacket(IPAddress(127, 0, 0, 1), 15060);
  udp.write(reinterpret_cast<const uint8_t*>(req.c_str()), req.length());
  udp.endPacket();
  uint32_t start = millis();
  while (millis() - start < 1000) {
    server.loop();
    const int size = udp.parsePacket();
    if (size > 0) {
      uint8_t buf[1500];
      size_t total = 0;
      while (total < sizeof(buf) && udp.available() > 0) {
        total += static_cast<size_t>(udp.read(buf + total, sizeof(buf) - total));
      }
      udp.flush();
      SipMessage msg;
      if (SipMessage::parse(buf, total, msg) && msg.isResponse() && msg.header("CSeq").endsWith("SUBSCRIBE")) {
        return msg.statusCode;
      }
    }
    delay(1);
  }
  return 0;
}
}  // namespace

// A phone that starts again subscribes with new Call-IDs: its old subscriptions are replaced, so they do
// not fill the table until they expire. Another phone (another port) keeps its own.
TEST_CASE(server_replaces_the_subscription_of_a_phone_that_started_again) {
  WiFiUDP udpServer, phone, other;
  SipServer server;
  CHECK(server.begin(udpServer, 15060, "127.0.0.1"));
  server.addUser("alice", "alice-secret");
  server.addUser("bob", "bob-secret");
  CHECK(phone.begin(15091));
  CHECK(other.begin(15092));
  CHECK(rawSubscribe(server, phone, 15091, "alice", "first", "bob", "presence") == 200);
  CHECK(rawSubscribe(server, phone, 15091, "alice", "firstdir", "directory", "directory") == 200);
  CHECK(server.subscriptionCount() == 2);
  // started again: the same subscriptions with new Call-IDs
  for (int i = 0; i < TINYSIP_MAX_SUBSCRIPTIONS + 2; i++) {
    const String id = "again" + String(i);
    CHECK(rawSubscribe(server, phone, 15091, "alice", id.c_str(), "bob", "presence") == 200);
    CHECK(rawSubscribe(server, phone, 15091, "alice", (id + "dir").c_str(), "directory", "directory") == 200);
  }
  CHECK(server.subscriptionCount() == 2);
  // alice on a second phone: its own subscription
  CHECK(rawSubscribe(server, other, 15092, "alice", "second", "bob", "presence") == 200);
  CHECK(server.subscriptionCount() == 3);
}

// A stored message older than TINYSIP_STORED_MESSAGE_MAX_AGE_S is dropped; one stored without a clock,
// and all of them while the clock is not set, stay
static uint32_t gTestClock = 0;
static uint32_t testClock() { return gTestClock; }
TEST_CASE(stored_messages_expire_after_their_maximum_age) {
  char dir[] = "/tmp/tinysip-expiryXXXXXX";
  CHECK(mkdtemp(dir) != nullptr);
  SDMMCFS fs;
  fs.setRoot(dir);
  SipClock::setClock(testClock);
  const uint32_t maxAge = static_cast<uint32_t>(TINYSIP_STORED_MESSAGE_MAX_AGE_S);
  for (int kind = 0; kind < 2; kind++) {  // in a file and in RAM
    fs.remove("/messages.json");
    SipFileMessageStore<SDMMCFS> file(fs, "/messages.json");
    SipRamMessageStore ram;
    SipMessageStore& store = kind == 0 ? static_cast<SipMessageStore&>(file) : ram;
    if (kind == 0) CHECK(file.begin());
    SipServer server;
    server.setMessageStore(store);
    gTestClock = 0;
    CHECK(store.add("carol", "<sip:alice@tinysip>;tag=1", "no time"));
    gTestClock = 1765180800;
    CHECK(store.add("carol", "<sip:alice@tinysip>;tag=2", "old"));
    gTestClock += maxAge / 2;
    CHECK(store.add("carol", "<sip:alice@tinysip>;tag=3", "new"));
    CHECK(server.expireStoredMessages() == 0);
    gTestClock += maxAge / 2 + 10;  // "old" is older than the maximum age now
    CHECK(server.expireStoredMessages() == 1);
    CHECK(store.count() == 2);
    SipStoredMessage m;
    CHECK(store.next("carol", 0, m) && m.text == "no time" && m.time == 0);
    CHECK(store.next("carol", m.id, m) && m.text == "new" && m.time == 1765180800 + maxAge / 2);
    if (kind == 0) {  // the times survive a restart of the file store
      SipFileMessageStore<SDMMCFS> again(fs, "/messages.json");
      CHECK(again.begin() && again.count() == 2);
      CHECK(again.next("carol", 0, m) && again.next("carol", m.id, m) && m.time == 1765180800 + maxAge / 2);
    }
    gTestClock = 0;  // the clock is not set: nothing expires
    CHECK(server.expireStoredMessages() == 0);
    gTestClock = 1765180800 + 3 * maxAge;
    CHECK(server.expireStoredMessages() == 1);
    CHECK(store.count() == 1);
  }
  SipClock::setClock(nullptr);
  fs.remove("/messages.json");
  rmdir(dir);
}
