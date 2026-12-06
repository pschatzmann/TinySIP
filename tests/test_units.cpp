// Unit tests of the parsers, digest authentication, SDP and RTP header code.

#include "TestHarness.h"
#include "TinySIP.h"
#include "TinySIP/SipJitterBuffer.h"
#include <string.h>

#include <functional>
#include <vector>

using namespace tinysip;

TEST_CASE(md5_known_vectors) {
  CHECK_STR(SipMD5::hexDigest(""), "d41d8cd98f00b204e9800998ecf8427e");
  CHECK_STR(SipMD5::hexDigest("abc"), "900150983cd24fb0d6963f7d28e17f72");
  CHECK_STR(SipMD5::hexDigest("The quick brown fox jumps over the lazy dog"),
            "9e107d9d372bb6826bd81d3542a419d6");
  // longer than one 64 byte block
  CHECK_STR(SipMD5::hexDigest("12345678901234567890123456789012345678901234567890123456789012345678901234567890"),
            "57edf4a22be3c955ac49da2e2107b67a");
}

TEST_CASE(uri_parse_and_build) {
  SipUri u;
  CHECK(u.parse("sip:alice@example.com"));
  CHECK_STR(u.user, "alice");
  CHECK_STR(u.host, "example.com");
  CHECK(u.port == 0);

  CHECK(u.parse("\"Bob\" <sip:bob@10.0.0.5:5070;transport=udp>;tag=1"));
  CHECK_STR(u.user, "bob");
  CHECK_STR(u.host, "10.0.0.5");
  CHECK(u.port == 5070);
  CHECK_STR(u.params, ";transport=udp");
  CHECK_STR(u.toString(), "sip:bob@10.0.0.5:5070;transport=udp");

  CHECK(!u.parse("mailto:bob@example.com"));
  CHECK_STR(SipUri::fromHeaderValue("\"Alice\" <sip:alice@x.org>;tag=abc"), "sip:alice@x.org");
  CHECK_STR(SipUri::fromHeaderValue("sip:alice@x.org;tag=abc"), "sip:alice@x.org");
  CHECK_STR(SipUri::make("carol", "example.net"), "sip:carol@example.net");
}

static const char* kInvite =
    "INVITE sip:bob@example.com SIP/2.0\r\n"
    "Via: SIP/2.0/UDP pc33.example.com;branch=z9hG4bK776asdhds\r\n"
    "Max-Forwards: 70\r\n"
    "To: Bob <sip:bob@example.com>\r\n"
    "From: Alice <sip:alice@example.com>;tag=1928301774\r\n"
    "Call-ID: a84b4c76e66710@pc33.example.com\r\n"
    "CSeq: 314159 INVITE\r\n"
    "v: SIP/2.0/UDP host2.example.com;branch=z9hG4bK999\r\n"
    "Contact: <sip:alice@pc33.example.com>\r\n"
    "Long-Header: first\r\n"
    " second\r\n"
    "Content-Type: application/sdp\r\n"
    "Content-Length: 4\r\n"
    "\r\n"
    "testIGNORED";

TEST_CASE(message_parse_request) {
  SipMessage m;
  CHECK(SipMessage::parse(String(kInvite), m));
  CHECK(m.isRequest);
  CHECK_STR(m.method, "INVITE");
  CHECK_STR(m.requestUri, "sip:bob@example.com");
  CHECK(m.countHeader("Via") == 2);  // compact form 'v' is expanded
  CHECK_STR(m.topViaBranch(), "z9hG4bK776asdhds");
  CHECK_STR(m.fromTag(), "1928301774");
  CHECK_STR(m.toTag(), "");
  CHECK_STR(m.callId(), "a84b4c76e66710@pc33.example.com");
  CHECK(m.cseqNumber() == 314159);
  CHECK_STR(m.cseqMethod(), "INVITE");
  CHECK_STR(m.fromUri(), "sip:alice@example.com");
  CHECK_STR(m.header("Long-Header"), "first second");  // folded line
  CHECK_STR(m.body, "test");                          // limited by Content-Length
}

TEST_CASE(message_serialize_roundtrip) {
  SipMessage m;
  CHECK(SipMessage::parse(String(kInvite), m));
  String text = m.serialize();
  SipMessage again;
  CHECK(SipMessage::parse(text, again));
  CHECK_STR(again.method, "INVITE");
  CHECK_STR(again.body, "test");
  CHECK_STR(again.header("Content-Length"), "4");
  CHECK_STR(again.topViaBranch(), "z9hG4bK776asdhds");
}

TEST_CASE(message_build_response) {
  SipMessage req = SipMessage::makeRequest("INVITE", "sip:bob@example.com");
  req.addHeader("Via", "SIP/2.0/UDP a;branch=z9hG4bKone");
  req.addHeader("From", "<sip:alice@example.com>;tag=f1");
  req.addHeader("To", "<sip:bob@example.com>");
  req.addHeader("Call-ID", "cid");
  req.addHeader("CSeq", "1 INVITE");

  SipMessage r = SipMessage::makeResponse(req, 180);
  CHECK(r.isResponse());
  CHECK(r.statusCode == 180);
  CHECK_STR(r.reason, "Ringing");
  CHECK_STR(r.serialize().substring(0, 17), "SIP/2.0 180 Ringi");
  r.addToTag("t9");
  CHECK_STR(r.toTag(), "t9");
  r.addToTag("other");  // keeps the first tag
  CHECK_STR(r.toTag(), "t9");

  // the response parses back with the same status line
  SipMessage parsed;
  CHECK(SipMessage::parse(r.serialize(), parsed));
  CHECK(parsed.statusCode == 180);
  CHECK_STR(parsed.callId(), "cid");
}

TEST_CASE(message_header_editing) {
  SipMessage m = SipMessage::makeRequest("OPTIONS", "sip:x@y");
  m.addHeader("Via", "one");
  m.addHeader("Via", "two");
  m.prependHeader("Via", "zero");
  CHECK_STR(m.header("Via", 0), "zero");
  CHECK_STR(m.header("Via", 2), "two");
  m.removeHeader("Via", 0);
  CHECK_STR(m.header("Via", 0), "one");
  m.setHeader("Max-Forwards", "5");
  CHECK_STR(m.header("max-forwards"), "5");
  CHECK(!SipMessage::parse(String("garbage without a start line\r\n\r\n"), m));
}

TEST_CASE(digest_rfc2617_vector) {
  // RFC 2617 section 3.5 example
  SipChallenge ch;
  CHECK(SipDigest::parseChallenge(
      "Digest realm=\"testrealm@host.com\", qop=\"auth,auth-int\", "
      "nonce=\"dcd98b7102dd2f0e8b11d0f600bfb0c093\", opaque=\"5ccc069c403ebaf9f0171e9517f40e41\"",
      ch));
  CHECK_STR(ch.realm, "testrealm@host.com");
  CHECK_STR(ch.qop, "auth");
  CHECK_STR(ch.opaque, "5ccc069c403ebaf9f0171e9517f40e41");

  String response = SipDigest::computeResponse("Mufasa", ch.realm, "Circle Of Life", "GET",
                                               "/dir/index.html", ch.nonce, "auth", "00000001",
                                               "0a4f113b");
  CHECK_STR(response, "6629fae49393a05397450978507c4ef1");
}

TEST_CASE(digest_authorization_roundtrip) {
  SipChallenge ch;
  SipDigest::parseChallenge("Digest realm=\"example.com\", nonce=\"abc123\", qop=\"auth\"", ch);
  SipCredentials creds{"alice", "secret"};
  String value = SipDigest::buildAuthorization(creds, ch, "REGISTER", "sip:example.com", 1, "cn");
  SipAuthorization a;
  CHECK(SipDigest::parseAuthorization(value, a));
  CHECK_STR(a.username, "alice");
  CHECK_STR(a.realm, "example.com");
  CHECK_STR(a.nonce, "abc123");
  CHECK_STR(a.uri, "sip:example.com");
  CHECK_STR(a.nc, "00000001");
  String expected = SipDigest::computeResponse("alice", "example.com", "secret", "REGISTER",
                                               "sip:example.com", "abc123", "auth", "00000001", "cn");
  CHECK_STR(a.response, expected);

  // without qop the response has no nc / cnonce
  SipChallenge plain;
  SipDigest::parseChallenge("Digest realm=\"r\", nonce=\"n\"", plain);
  CHECK_STR(plain.qop, "");
  String v2 = SipDigest::buildAuthorization(creds, plain, "INVITE", "sip:x@r", 1, "cn");
  CHECK(v2.indexOf("qop=") < 0);
}

TEST_CASE(sdp_offer_answer) {
  SipSdpInfo offer = SipSdp::parse(SipSdp::offer("192.168.1.20", 10000));
  CHECK(offer.valid);
  CHECK_STR(offer.address, "192.168.1.20");
  CHECK(offer.audioPort == 10000);
  CHECK(offer.payloadType == SipSdp::PT_PCMU);  // PCMU preferred

  SipSdpInfo answer = SipSdp::parse(SipSdp::answer("10.0.0.2", 12000, SipSdp::PT_PCMA));
  CHECK(answer.valid);
  CHECK(answer.payloadType == SipSdp::PT_PCMA);
  CHECK(answer.audioPort == 12000);

  SipSdpInfo onlyAlaw = SipSdp::parse(
      "v=0\r\nc=IN IP4 10.1.1.1\r\nm=audio 4000 RTP/AVP 97 8\r\na=rtpmap:97 opus/48000\r\n");
  CHECK(onlyAlaw.valid);
  CHECK(onlyAlaw.payloadType == SipSdp::PT_PCMA);

  SipSdpInfo none = SipSdp::parse("v=0\r\nm=audio 4000 RTP/AVP 97\r\n");
  CHECK(!none.valid);
}

// G.722 is offered first only when asked for, and taken only when it is allowed and offered
TEST_CASE(sdp_offers_and_takes_g722_when_asked) {
  const String wide = SipSdp::offer("192.168.1.20", 10000, true);
  CHECK(wide.indexOf("RTP/AVP 9 0 8") >= 0);
  CHECK(wide.indexOf("a=rtpmap:9 G722/8000") >= 0);  // the RTP clock of G.722 is 8000 (RFC 3551)
  CHECK(SipSdp::offer("192.168.1.20", 10000).indexOf("G722") < 0);
  CHECK(SipSdp::parse(wide, true).payloadType == SipSdp::PT_G722);
  CHECK(SipSdp::parse(wide).payloadType == SipSdp::PT_PCMU);  // a G.711-only side (the auto reply)
  CHECK(SipSdp::parse(SipSdp::offer("10.0.0.1", 4000), true).payloadType == SipSdp::PT_PCMU);
  SipSdpInfo answer = SipSdp::parse(SipSdp::answer("10.0.0.2", 12000, SipSdp::PT_G722), true);
  CHECK(answer.valid && answer.payloadType == SipSdp::PT_G722);
  CHECK(SipSdp::answer("10.0.0.2", 12000, SipSdp::PT_G722).indexOf("a=rtpmap:9 G722/8000") >= 0);
  CHECK(SipSdp::sampleRateOf(SipSdp::PT_G722) == 16000);
  CHECK(SipSdp::sampleRateOf(SipSdp::PT_PCMA) == 8000);
}

TEST_CASE(rtp_header_roundtrip) {
  SipRtpHeader h;
  h.payloadType = 8;
  h.marker = true;
  h.sequence = 0xFFFE;
  h.timestamp = 0x12345678;
  h.ssrc = 0xDEADBEEF;
  uint8_t packet[SipRtp::HEADER_SIZE + 4] = {0};
  SipRtp::writeHeader(packet, h);
  packet[12] = 1;
  packet[15] = 4;

  SipRtpHeader p;
  const uint8_t* payload = nullptr;
  size_t payloadLen = 0;
  CHECK(SipRtp::parse(packet, sizeof(packet), p, payload, payloadLen));
  CHECK(p.payloadType == 8);
  CHECK(p.marker);
  CHECK(p.sequence == 0xFFFE);
  CHECK(p.timestamp == 0x12345678);
  CHECK(p.ssrc == 0xDEADBEEF);
  CHECK(payloadLen == 4);
  CHECK(payload[0] == 1);
  CHECK(payload[3] == 4);

  CHECK(!SipRtp::parse(packet, 5, p, payload, payloadLen));  // too short
  uint8_t badVersion[12] = {0x00};
  CHECK(!SipRtp::parse(badVersion, sizeof(badVersion), p, payload, payloadLen));
}

namespace {
class CapturePrint : public Print {
 public:
  String text;
  size_t write(uint8_t c) override {
    text += (char)c;
    return 1;
  }
};
}  // namespace

TEST_CASE(logger_levels) {
  CapturePrint out;
  SipLogger& log = SipLogger::logger;
  SipLogLevel previous = log.level();
  log.setOutput(out);

  log.setLevel(SipLogLevel::Warn);
  SIP_LOG_ERROR("test", "boom");
  SIP_LOG_WARN("test", "careful");
  SIP_LOG_INFO("test", "hidden info");
  SIP_LOG_DEBUG("test", "hidden debug");
  CHECK(out.text.indexOf("[ERROR] test: boom") >= 0);
  CHECK(out.text.indexOf("[WARN ] test: careful") >= 0);
  CHECK(out.text.indexOf("hidden") < 0);

  out.text = "";
  log.setLevel(SipLogLevel::Trace);
  SIP_LOG_TRACE("test", "all");
  CHECK(out.text.indexOf("[TRACE] test: all") >= 0);

  out.text = "";
  log.setLevel(SipLogLevel::Off);
  SIP_LOG_ERROR("test", "silent");
  CHECK(out.text.length() == 0);

  CHECK(log.isEnabled(SipLogLevel::Error) == false);
  log.setLevel(SipLogLevel::Info);
  CHECK(log.isEnabled(SipLogLevel::Info));
  CHECK(!log.isEnabled(SipLogLevel::Debug));

  log.setOutput((Print*)nullptr);  // back to Serial
  log.setLevel(previous);
}

TEST_CASE(json_users_roundtrip) {
  SipServer first;
  CHECK(first.addUser("alice", "al\"ice-pw"));
  CHECK(first.addUser("bob", "bob-secret"));
  StringPrint saved;
  CHECK(first.saveUsers(saved));

  // the document is read back by a server that has no users yet
  SipServer second;
  CHECK(second.loadUsers(saved.text));
  StringPrint again;
  CHECK(second.saveUsers(again));
  CHECK_STR(again.text, saved.text.c_str());
}

TEST_CASE(json_users_with_and_without_numbers_load_in_any_order) {
  // alice gets no number, bob asks for 100: the automatic numbering must not take it
  SipServer s;
  CHECK(s.loadUsers("{\"users\":[{\"name\":\"alice\",\"password\":\"a\"},"
                    "{\"name\":\"bob\",\"password\":\"b\",\"extension\":\"100\"}]}"));
  CHECK_STR(s.extensionOf("bob").c_str(), "100");
  CHECK_STR(s.extensionOf("alice").c_str(), "101");
  // two users asking for the same number: the document does not fit
  SipServer t;
  CHECK(!t.loadUsers("{\"users\":[{\"name\":\"a\",\"password\":\"p\",\"extension\":\"7\"},"
                     "{\"name\":\"b\",\"password\":\"p\",\"extension\":\"7\"}]}"));
}

TEST_CASE(extension_length_is_kept_between_1_and_9_digits) {
  SipServer s;
  s.setExtensionLength(0);
  CHECK(s.extensionLengthOf() == 1);
  s.setExtensionLength(12);
  CHECK(s.extensionLengthOf() == 9);
  s.setExtensionLength(4);
  CHECK(s.extensionLengthOf() == 4);
  CHECK(s.freeExtension().length() == 4);
}

TEST_CASE(user_names_longer_than_the_directory_allows_are_refused) {
  SipServer s;
  String longName;
  for (size_t i = 0; i < SipServer::kMaxUserName; i++) longName += 'x';
  CHECK(s.addUser(longName, "p"));
  CHECK(!s.addUser(longName + "x", "p"));  // one byte more: the directory could not read it
}

TEST_CASE(json_users_rejects_bad_documents) {
  SipServer s;
  CHECK(!s.loadUsers("{\"users\":[{\"name\":\"x\"}]}"));  // no password
  CHECK(!s.loadUsers("{\"users\":[{\"name\":"));          // truncated
  CHECK(!s.loadUsers("{\"users\":[{\"password\":\"p\"}]}"));  // password without name
  CHECK(s.loadUsers("{\"users\":[]}"));
}

TEST_CASE(json_bindings_empty) {
  SipServer s;
  StringPrint out;
  CHECK(s.saveBindings(out));
  CHECK_STR(out.text.c_str(), "{\"bindings\":[]}");
}

TEST_CASE(utilities) {
  String params = "username=\"a,b;c\", realm=\"r\", nc=00000001";
  String value;
  CHECK(sipFindParam(params, "username", value));
  CHECK_STR(value, "a,b;c");
  CHECK(sipFindParam(params, "NC", value));
  CHECK_STR(value, "00000001");
  CHECK(!sipFindParam(params, "opaque", value));
  CHECK(sipHasParam(";branch=x;rport", "rport"));
  CHECK(!sipHasParam(";branch=x", "rport"));
  CHECK(sipToLong("3600", -1) == 3600);
  CHECK(sipToLong("abc", -1) == -1);
  CHECK_STR(sipHex(0xABC, 8), "00000abc");
  CHECK(sipRandomBranch().startsWith("z9hG4bK"));
}

TEST_CASE(directory_document_is_read_with_tinyjson) {
  // the document a phone gets from sip:directory@<domain>
  const char* doc = "{\"version\":12,\"users\":[{\"name\":\"Alice\",\"number\":\"1001\",\"online\":true},"
                    "{\"name\":\"Bob\",\"number\":\"1002\",\"online\":false}]}";
  std::vector<DirectoryUser> users;
  uint32_t version = 0;
  CHECK(parseDirectory(doc, strlen(doc), users, &version));
  CHECK(version == 12);
  CHECK(users.size() == 2);
  CHECK_STR(users[0].name.c_str(), "Alice");
  CHECK_STR(users[0].number.c_str(), "1001");
  CHECK(users[0].online);
  CHECK_STR(users[1].name.c_str(), "Bob");
  CHECK_STR(users[1].number.c_str(), "1002");
  CHECK(!users[1].online);
}

TEST_CASE(directory_document_without_numbers_and_malformed_json) {
  const char* doc = "{\"version\":1,\"users\":[{\"name\":\"carol\",\"number\":\"\",\"online\":false}]}";
  std::vector<DirectoryUser> users;
  CHECK(parseDirectory(doc, strlen(doc), users));
  CHECK(users.size() == 1 && users[0].number.length() == 0);
  const char* bad = "{\"version\":1,\"users\":[{\"name\":";
  std::vector<DirectoryUser> none;
  CHECK(!parseDirectory(bad, strlen(bad), none));
}
TEST_CASE(directory_entry_fields_may_come_in_any_order) {
  const char* doc = "{\"users\":[{\"number\":\"1001\",\"online\":true,\"name\":\"Alice\"},"
                    "{\"online\":false,\"name\":\"Bob\"}]}";
  std::vector<DirectoryUser> users;
  CHECK(parseDirectory(doc, strlen(doc), users));
  CHECK(users.size() == 2);
  CHECK_STR(users[0].name.c_str(), "Alice");
  CHECK_STR(users[0].number.c_str(), "1001");
  CHECK(users[0].online);
  CHECK_STR(users[1].name.c_str(), "Bob");
  CHECK(users[1].number.length() == 0);
  CHECK(!users[1].online);
  // a scalar where an entry belongs is refused
  std::vector<DirectoryUser> bad;
  const char* wrong = "{\"users\":[1]}";
  CHECK(!parseDirectory(wrong, strlen(wrong), bad));
}

TEST_CASE(known_callers_are_the_contacts_added_by_hand_or_from_the_server) {
  ContactList list("alice", 16);
  std::vector<DirectoryUser> users(1);
  users[0].name = "bob"; users[0].number = "102"; users[0].online = true;
  CHECK(list.setDirectory(users));
  CHECK(list.add("dave", kSourceManual));
  ContactNumber mobile;
  mobile.label = "mobile";
  mobile.number = "+41 (79) 123-45";
  CHECK(list.setManualNumbers("dave", {mobile}));
  PhoneInfo eve;
  eve.name = "eve";
  eve.address = IPAddress(127, 0, 0, 1);
  eve.port = 5070;
  list.discovered(eve, 1000);
  CHECK(list.isListed("eve"));

  CHECK(list.isKnownCaller("bob"));         // the server's user
  CHECK(list.isKnownCaller("BOB"));         // names are compared without case
  CHECK(list.isKnownCaller("102"));         // ... or by the server's number
  CHECK(list.isKnownCaller("dave"));        // added by hand
  CHECK(list.isKnownCaller("+417912345"));  // a number of a contact, in its dialed form
  CHECK(!list.isKnownCaller("eve"));        // only found on the network
  CHECK(!list.isKnownCaller("alice"));      // this phone
  CHECK(!list.isKnownCaller("mallory"));
  CHECK(!list.isKnownCaller(""));
}

TEST_CASE(one_address_list_takes_rows_from_each_source) {
  // the server, discovery and the user add rows to the same list; a source changes only its own bits
  ContactList list("alice", 16);
  std::vector<DirectoryUser> users(3);
  users[0].name = "bob";   users[0].number = "102"; users[0].online = false;
  users[1].name = "carol"; users[1].number = "103"; users[1].online = true;
  users[2].name = "alice"; users[2].number = "101"; users[2].online = true;  // this phone: listed, not addable
  CHECK(list.setDirectory(users));
  CHECK(list.rows().size() == 3);                 // alice (this phone), bob, carol
  CHECK(list.rows()[0].name == "alice" && list.rows()[0].number() == "101" && list.rows()[0].isOnline());
  CHECK(!list.canAdd("alice"));
  CHECK(!list.setDirectory(users));                // the same users: nothing changed

  CHECK(list.add("bob", kSourceManual));          // bob is also a user of the server
  CHECK(list.add("dave", kSourceManual));
  CHECK(!list.add("alice", kSourceManual));       // own name refused

  std::vector<PhoneInfo> heard(2);
  heard[0].name = "bob";   heard[0].address = IPAddress(10, 0, 0, 7); heard[0].port = 5070;
  heard[1].name = "erin";  heard[1].number = "105"; heard[1].address = IPAddress(10, 0, 0, 9); heard[1].port = 5062;
  CHECK(list.discovered(heard[0], 1000));
  CHECK(list.discovered(heard[1], 1000));

  const auto& rows = list.rows();
  CHECK(rows.size() == 5);  // alice, bob, carol, dave, erin: sorted by name
  for (size_t i = 1; i < rows.size(); i++) CHECK(rows[i - 1].name < rows[i].name);
  const PhoneContact& bob = rows[1];
  CHECK(bob.name == "bob" && bob.sources == (kSourceServer | kSourceManual | kSourceDiscovery));
  CHECK(sourceNames(bob.sources) == "Server, Discovery, Manual");
  CHECK(bob.number() == "102");                    // the server's number wins
  CHECK(bob.isOnline());
  CHECK(bob.dialTarget() == "bob@10.0.0.7:5070");  // the address is known: dialed there
  CHECK(rows[2].name == "carol" && rows[2].sources == kSourceServer && rows[2].dialTarget() == "carol");
  CHECK(rows[3].name == "dave" && rows[3].sources == kSourceManual && !rows[3].isOnline());
  CHECK(rows[4].name == "erin" && rows[4].number() == "105" && rows[4].has(kSourceDiscovery));

  // discovery sees nothing: its bits go, erin (discovery only) is gone, bob keeps the server and manual
  CHECK(list.forgetDiscovered());
  CHECK(list.rows().size() == 4);
  CHECK(!list.isListed("erin"));
  CHECK(list.rows()[1].dialTarget() == "bob" && !list.rows()[1].has(kSourceDiscovery));
  CHECK(!list.forgetDiscovered());                // nothing changed

  // a manual contact that is removed keeps the server's row, and the removed row goes
  list.remove("bob", kSourceManual);
  CHECK(list.isListed("bob") && list.rows()[1].sources == kSourceServer);
  list.remove("dave", kSourceManual);
  CHECK(!list.isListed("dave"));

  // Discover: the server's and discovered rows go, the manual ones stay
  ContactList discover("alice", 16);
  CHECK(discover.setDirectory(users));
  CHECK(discover.add("bob", kSourceManual));
  CHECK(discover.dropNonManual());
  CHECK(discover.rows().size() == 1 && discover.rows()[0].name == "bob");
  CHECK(discover.rows()[0].sources == kSourceManual);

  // the list holds at most maxRows rows
  ContactList small("alice", 2);
  CHECK(small.add("a", kSourceManual) && small.add("b", kSourceManual));
  CHECK(!small.add("c", kSourceManual));
}

#if defined(TINYSIP_HAS_PHONE_DISCOVERY)
TEST_CASE(discovery_interval_is_limited_and_sets_the_expiry) {
  // the interval is kept between 500 ms and one hour; the expiry is 5 intervals, at least 10 s
  PhoneDiscovery discovery;
  CHECK(discovery.interval() == 2000);
  CHECK(discovery.expireMs() == 10000);
  discovery.setInterval(60000);  // a minute
  CHECK(discovery.interval() == 60000);
  CHECK(discovery.expireMs() == 300000);
  discovery.setInterval(10);  // too short: 500 ms
  CHECK(discovery.interval() == 500);
  CHECK(discovery.expireMs() == 10000);
  discovery.setInterval(99999999);  // too long: one hour
  CHECK(discovery.interval() == 3600000);
  CHECK(discovery.expireMs() == 18000000);
}
#endif  // TINYSIP_HAS_PHONE_DISCOVERY

TEST_CASE(phones_not_heard_for_the_expiry_leave_the_list) {
  ContactList list("alice", 16);
  PhoneInfo bob;
  bob.name = "bob";
  bob.address = IPAddress(10, 0, 0, 7);
  bob.port = 5070;
  CHECK(list.discovered(bob, 1000));
  CHECK(!list.expireDiscovered(5000, 10000));    // heard 4 s ago: kept
  CHECK(list.has("bob", kSourceDiscovery));
  CHECK(list.expireDiscovered(11001, 10000));    // not heard for more than 10 s: gone
  CHECK(!list.isListed("bob"));
}

// ---- jitter buffer ----

namespace {
// What playout() handed out: the first byte of each packet (its number), -1 for a lost one
struct JitterLog {
  std::vector<int> played;
  void operator()(const uint8_t* data, size_t) { played.push_back(data ? data[0] : -1); }
};
void pushPacket(tinysip::SipJitterBuffer& jb, uint16_t seq, uint8_t id, uint32_t now) {
  uint8_t data[160];
  memset(data, id, sizeof(data));
  jb.push(seq, data, sizeof(data), now);
}
}  // namespace

TEST_CASE(jitter_buffer_waits_for_the_prefill_and_plays_in_order) {
  tinysip::SipJitterBuffer jb;
  jb.reset();
  JitterLog log;
  pushPacket(jb, 101, 2, 0);  // the second packet comes first
  jb.playout(10, std::ref(log));
  CHECK(log.played.empty());  // one packet, waited 10 ms: not yet
  pushPacket(jb, 100, 1, 15);
  jb.playout(15, std::ref(log));  // two packets: starts, nothing due at once
  CHECK(log.played.empty());
  jb.playout(16, std::ref(log));
  CHECK(log.played.size() == 1 && log.played[0] == 1);  // 100 before 101
  jb.playout(36, std::ref(log));
  CHECK(log.played.size() == 2 && log.played[1] == 2);
  CHECK(jb.lost() == 0);
}

TEST_CASE(jitter_buffer_starts_after_the_prefill_time_with_one_packet) {
  tinysip::SipJitterBuffer jb;
  jb.reset();
  JitterLog log;
  pushPacket(jb, 7, 1, 0);
  jb.playout(39, std::ref(log));
  jb.playout(40, std::ref(log));  // 40 ms: starts
  jb.playout(41, std::ref(log));
  CHECK(log.played.size() == 1);
}

TEST_CASE(jitter_buffer_conceals_a_lost_packet_and_drops_a_late_one) {
  tinysip::SipJitterBuffer jb;
  jb.reset();
  JitterLog log;
  pushPacket(jb, 1, 1, 0);
  pushPacket(jb, 3, 3, 0);  // 2 is missing
  for (uint32_t t = 0; t <= 60; t += 10) jb.playout(t, std::ref(log));
  CHECK(log.played.size() == 3);
  CHECK(log.played[0] == 1 && log.played[1] == -1 && log.played[2] == 3);
  CHECK(jb.lost() == 1);
  uint8_t data[160] = {2};
  CHECK(!jb.push(2, data, sizeof(data), 61));  // after its turn
  CHECK(jb.late() == 1);
}

TEST_CASE(jitter_buffer_ignores_a_duplicate_and_a_too_large_packet) {
  tinysip::SipJitterBuffer jb;
  jb.reset();
  uint8_t data[tinysip::SipJitterBuffer::kSlotBytes + 1] = {0};
  CHECK(jb.push(5, data, 160, 0));
  CHECK(!jb.push(5, data, 160, 0));
  CHECK(!jb.push(6, data, sizeof(data), 0));
  CHECK(jb.count() == 1);
}

TEST_CASE(jitter_buffer_waits_again_after_it_ran_empty) {
  tinysip::SipJitterBuffer jb;
  jb.reset();
  JitterLog log;
  pushPacket(jb, 10, 1, 0);
  pushPacket(jb, 11, 2, 0);
  for (uint32_t t = 0; t <= 100; t += 10) jb.playout(t, std::ref(log));  // both played, then empty
  CHECK(log.played.size() == 2);
  CHECK(!jb.isPlaying());
  pushPacket(jb, 14, 5, 200);  // the sender paused (12, 13 were never sent)
  pushPacket(jb, 15, 6, 200);
  for (uint32_t t = 200; t <= 240; t += 10) jb.playout(t, std::ref(log));
  CHECK(log.played.size() == 4);
  CHECK(log.played[2] == 5 && log.played[3] == 6);  // no lost packets for the pause
  CHECK(jb.lost() == 0);
}

TEST_CASE(jitter_buffer_drops_a_packet_when_the_delay_stays_high) {
  tinysip::SipJitterBuffer jb;
  jb.reset();
  JitterLog log;
  uint16_t seq = 0;
  for (int i = 0; i < 8; i++) pushPacket(jb, seq++, 1, 0);  // a burst: 160 ms waiting
  jb.playout(0, std::ref(log));
  for (uint32_t t = 20; t <= 1200; t += 20) {  // then one packet each 20 ms
    pushPacket(jb, seq++, 1, t);
    jb.playout(t, std::ref(log));
  }
  CHECK(jb.dropped() == 1);  // one second with more than 3 waiting
  CHECK(jb.count() < 8);
}

TEST_CASE(jitter_buffer_handles_the_sequence_wrap_and_a_new_sequence) {
  tinysip::SipJitterBuffer jb;
  jb.reset();
  JitterLog log;
  pushPacket(jb, 65535, 1, 0);
  pushPacket(jb, 0, 2, 0);
  jb.playout(0, std::ref(log));
  jb.playout(40, std::ref(log));
  CHECK(log.played.size() == 2 && log.played[1] == 2);
  pushPacket(jb, 30000, 3, 50);  // the sender started anew
  pushPacket(jb, 30001, 4, 50);
  jb.playout(50, std::ref(log));
  jb.playout(90, std::ref(log));
  CHECK(log.played.size() == 4 && log.played[2] == 3 && log.played[3] == 4);
}

TEST_CASE(jitter_buffer_drops_what_was_due_while_loop_was_not_called) {
  tinysip::SipJitterBuffer jb;
  jb.reset();
  JitterLog log;
  uint16_t seq = 0;
  for (int i = 0; i < 2; i++) pushPacket(jb, seq++, 1, 0);
  jb.playout(0, std::ref(log));
  uint32_t t = 0;
  for (; t <= 200; t += 20) {  // steady: one packet in, one played
    pushPacket(jb, seq++, 1, t);
    jb.playout(t, std::ref(log));
  }
  // loop() stalls for 160 ms: the packets of that time arrive together afterwards
  for (int i = 0; i < 8; i++) pushPacket(jb, seq++, 1, t + 160);
  const size_t before = log.played.size();
  jb.playout(t + 160, std::ref(log));
  CHECK(log.played.size() - before <= 3);  // at most 40 ms at once (and the one in progress)
  CHECK(jb.dropped() >= 5);
}
