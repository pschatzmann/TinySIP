// Fuzz tests of the readers that take data from the network: SIP messages, URIs, digest headers,
// SDP, the user directory (JSON), RTP and mDNS packets. Valid samples are mutated (bytes flipped,
// inserted, deleted, repeated, cut, mixed with other samples) and fed to each reader, and to a
// SipServer, a SipClient and TinyMDNS through a UDP object that delivers them (no network).
//
// A reader must not crash, hang or read outside its input; the result is not checked. In
// tinysip_tests each target runs a few hundred inputs; the tinysip_fuzz target (built with
// AddressSanitizer and UBSan) runs many more:
//
//   FUZZ_ITERATIONS=200000 FUZZ_SEED=7 build/tests/tinysip_fuzz
//
// FUZZ_SEED repeats a run (the seed is printed when a target fails).

#include <Udp.h>
#include <stdlib.h>

#include <deque>
#include <string>
#include <vector>

#include "TestHarness.h"
#include "TinySIP.h"

using namespace tinysip;

namespace {

// ------------------------------------------------------------------ mutation

/// xorshift: the same seed gives the same inputs
struct Random {
  uint64_t s;
  explicit Random(uint64_t seed) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}
  uint32_t next() {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return static_cast<uint32_t>(s >> 11);
  }
  size_t below(size_t n) { return n ? next() % n : 0; }
};

uint64_t seedFromEnv() {
  const char* v = getenv("FUZZ_SEED");
  return v ? strtoull(v, nullptr, 10) : 20261206ull;
}

int iterations(int fallback) {
  const char* v = getenv("FUZZ_ITERATIONS");
  return v ? atoi(v) : fallback;
}

using Bytes = std::string;  // binary safe

// tokens that the readers look for: separators, quotes, numbers at their limits
const char* const kTokens[] = {"\r\n", "\r\n\r\n", "\n", ":", ";", ",", "<", ">", "\"", "=", "@", "sip:",
                               "SIP/2.0", " ", "\t", "%", "0", "-1", "4294967296", "99999999999999999999",
                               "Content-Length: 99999", "branch=", "tag=", "{", "}", "[", "]", "\\u0000",
                               "\\", "\x00", "\xff", "\xc3\xa9"};

Bytes mutate(const Bytes& in, const std::vector<Bytes>& corpus, Random& r) {
  Bytes b = in;
  const int steps = 1 + static_cast<int>(r.below(6));
  for (int k = 0; k < steps; k++) {
    switch (r.below(8)) {
      case 0:  // flip a byte
        if (!b.empty()) b[r.below(b.size())] = static_cast<char>(r.next());
        break;
      case 1:  // insert random bytes
        b.insert(r.below(b.size() + 1), Bytes(1 + r.below(8), static_cast<char>(r.next())));
        break;
      case 2:  // delete a range
        if (!b.empty()) {
          const size_t at = r.below(b.size());
          b.erase(at, 1 + r.below(b.size() - at));
        }
        break;
      case 3:  // repeat a range
        if (!b.empty()) {
          const size_t at = r.below(b.size());
          const Bytes part = b.substr(at, 1 + r.below(64));
          b.insert(r.below(b.size() + 1), part.size() > 0 ? part : Bytes("x"));
        }
        break;
      case 4:  // cut
        b.resize(r.below(b.size() + 1));
        break;
      case 5: {  // a token
        const char* t = kTokens[r.below(sizeof(kTokens) / sizeof(kTokens[0]))];
        b.insert(r.below(b.size() + 1), Bytes(t, t[0] ? strlen(t) : 1));
        break;
      }
      case 6: {  // mix with another sample
        const Bytes& other = corpus[r.below(corpus.size())];
        const size_t cut = r.below(b.size() + 1);
        b = b.substr(0, cut) + other.substr(r.below(other.size() + 1));
        break;
      }
      default:  // a long run (buffers, numbers)
        b.insert(r.below(b.size() + 1), Bytes(r.below(2000), static_cast<char>("a9 ;\r"[r.below(5)])));
        break;
    }
  }
  if (b.size() > 4000) b.resize(4000);
  return b;
}

String toString(const Bytes& b) {
  String s;
  s.reserve(b.size());
  for (char c : b) s += c;
  return s;
}

// ------------------------------------------------------------------ samples

const char* const kSipSamples[] = {
    "INVITE sip:bob@127.0.0.1:5062 SIP/2.0\r\n"
    "Via: SIP/2.0/UDP 127.0.0.1:5061;branch=z9hG4bKabc;rport\r\n"
    "Max-Forwards: 70\r\n"
    "From: \"Alice\" <sip:alice@127.0.0.1>;tag=a1\r\n"
    "To: <sip:bob@127.0.0.1>\r\n"
    "Call-ID: c1@127.0.0.1\r\n"
    "CSeq: 1 INVITE\r\n"
    "Contact: <sip:alice@127.0.0.1:5061;transport=udp>\r\n"
    "Content-Type: application/sdp\r\n"
    "Content-Length: 129\r\n\r\n"
    "v=0\r\no=- 1 1 IN IP4 127.0.0.1\r\ns=-\r\nc=IN IP4 127.0.0.1\r\nt=0 0\r\n"
    "m=audio 40000 RTP/AVP 0 8 101\r\na=rtpmap:0 PCMU/8000\r\na=rtpmap:8 PCMA/8000\r\n",

    "REGISTER sip:127.0.0.1 SIP/2.0\r\n"
    "Via: SIP/2.0/UDP 127.0.0.1:5061;branch=z9hG4bKreg\r\n"
    "From: <sip:alice@127.0.0.1>;tag=r1\r\n"
    "To: <sip:alice@127.0.0.1>\r\n"
    "Call-ID: reg@127.0.0.1\r\n"
    "CSeq: 2 REGISTER\r\n"
    "Contact: <sip:alice@127.0.0.1:5061>;expires=3600\r\n"
    "Authorization: Digest username=\"alice\", realm=\"127.0.0.1\", nonce=\"00000001abcdef0123456789abcdef01\", "
    "uri=\"sip:127.0.0.1\", response=\"0123456789abcdef0123456789abcdef\", algorithm=MD5, qop=auth, nc=00000001, "
    "cnonce=\"xyz\"\r\n"
    "X-TinySIP-Password: secret\r\n"
    "Expires: 3600\r\n"
    "Content-Length: 0\r\n\r\n",

    "SIP/2.0 401 Unauthorized\r\n"
    "Via: SIP/2.0/UDP 127.0.0.1:5061;branch=z9hG4bKreg\r\n"
    "From: <sip:alice@127.0.0.1>;tag=r1\r\n"
    "To: <sip:alice@127.0.0.1>;tag=s1\r\n"
    "Call-ID: reg@127.0.0.1\r\n"
    "CSeq: 1 REGISTER\r\n"
    "WWW-Authenticate: Digest realm=\"127.0.0.1\", nonce=\"00000001abcdef\", algorithm=MD5, qop=\"auth,auth-int\"\r\n"
    "Content-Length: 0\r\n\r\n",

    "SIP/2.0 200 OK\r\n"
    "Via: SIP/2.0/UDP 127.0.0.1:5061;branch=z9hG4bKabc\r\n"
    "From: <sip:alice@127.0.0.1>;tag=a1\r\n"
    "To: <sip:bob@127.0.0.1>;tag=b1\r\n"
    "Call-ID: c1@127.0.0.1\r\n"
    "CSeq: 1 INVITE\r\n"
    "Contact: <sip:bob@127.0.0.1:5062>\r\n"
    "Content-Type: application/sdp\r\n"
    "Content-Length: 80\r\n\r\n"
    "v=0\r\nc=IN IP4 127.0.0.1\r\nm=audio 40002 RTP/AVP 8\r\na=rtpmap:8 PCMA/8000\r\n",

    "NOTIFY sip:alice@127.0.0.1:5061 SIP/2.0\r\n"
    "Via: SIP/2.0/UDP 127.0.0.1:5060;branch=z9hG4bKn1\r\n"
    "From: <sip:tinysip-directory@127.0.0.1>;tag=d1\r\n"
    "To: <sip:alice@127.0.0.1>;tag=w1\r\n"
    "Call-ID: dir@127.0.0.1\r\n"
    "CSeq: 1 NOTIFY\r\n"
    "Event: directory\r\n"
    "Subscription-State: active;expires=3600\r\n"
    "Content-Type: application/json\r\n\r\n"
    "{\"version\":3,\"users\":[{\"name\":\"alice\",\"number\":\"100\",\"online\":true},"
    "{\"name\":\"bob\",\"number\":\"101\",\"online\":false}]}",

    "NOTIFY sip:alice@127.0.0.1:5061 SIP/2.0\r\n"
    "Via: SIP/2.0/UDP 127.0.0.1:5060;branch=z9hG4bKn2\r\n"
    "From: <sip:bob@127.0.0.1>;tag=p1\r\n"
    "To: <sip:alice@127.0.0.1>;tag=w2\r\n"
    "Call-ID: pres@127.0.0.1\r\n"
    "CSeq: 2 NOTIFY\r\n"
    "Event: presence\r\n"
    "Subscription-State: terminated;reason=timeout\r\n"
    "Content-Type: application/pidf+xml\r\n\r\n"
    "<?xml version=\"1.0\"?><presence entity=\"sip:bob@127.0.0.1\"><tuple id=\"t\"><status><basic>open</basic>"
    "</status></tuple></presence>",

    "SUBSCRIBE sip:bob@127.0.0.1 SIP/2.0\r\n"
    "Via: SIP/2.0/UDP 127.0.0.1:5061;branch=z9hG4bKs1\r\n"
    "From: <sip:alice@127.0.0.1>;tag=w2\r\n"
    "To: <sip:bob@127.0.0.1>\r\n"
    "Call-ID: pres@127.0.0.1\r\n"
    "CSeq: 1 SUBSCRIBE\r\n"
    "Event: presence;id=1\r\n"
    "Expires: 600\r\n"
    "Contact: <sip:alice@127.0.0.1:5061>\r\n\r\n",

    "REFER sip:bob@127.0.0.1:5062 SIP/2.0\r\n"
    "Via: SIP/2.0/UDP 127.0.0.1:5061;branch=z9hG4bKr1\r\n"
    "From: <sip:alice@127.0.0.1>;tag=a1\r\n"
    "To: <sip:bob@127.0.0.1>;tag=b1\r\n"
    "Call-ID: c1@127.0.0.1\r\n"
    "CSeq: 3 REFER\r\n"
    "Refer-To: <sip:carol@127.0.0.1>\r\n"
    "Referred-By: <sip:alice@127.0.0.1>\r\n\r\n",

    "BYE sip:bob@127.0.0.1:5062 SIP/2.0\r\n"
    "Via: SIP/2.0/UDP 127.0.0.1:5061;branch=z9hG4bKb1\r\n"
    "Via: SIP/2.0/UDP 10.0.0.1:5060;branch=z9hG4bKb0\r\n"
    "From: <sip:alice@127.0.0.1>;tag=a1\r\n"
    "To: <sip:bob@127.0.0.1>;tag=b1\r\n"
    "Call-ID: c1@127.0.0.1\r\n"
    "CSeq: 4 BYE\r\n\r\n",

    "MESSAGE sip:bob@127.0.0.1 SIP/2.0\r\n"
    "Via: SIP/2.0/UDP 127.0.0.1:5061;branch=z9hG4bKm1\r\n"
    "From: <sip:alice@127.0.0.1>;tag=a9\r\n"
    "To: <sip:bob@127.0.0.1>\r\n"
    "Call-ID: m1@127.0.0.1\r\n"
    "CSeq: 1 MESSAGE\r\n"
    "Max-Forwards: 70\r\n"
    "Content-Type: text/plain;charset=UTF-8\r\n"
    "Content-Length: 11\r\n\r\n"
    "Hello there",

    "CANCEL sip:bob@127.0.0.1 SIP/2.0\nVia: SIP/2.0/UDP 127.0.0.1:5061;branch=z9hG4bKabc\n"
    "From: <sip:alice@127.0.0.1>;tag=a1\nTo: <sip:bob@127.0.0.1>\nCall-ID: c1@127.0.0.1\nCSeq: 1 CANCEL\n\n",
};

const char* const kUriSamples[] = {
    "sip:alice@127.0.0.1",          "sip:alice@127.0.0.1:5061;transport=udp", "sips:bob@example.com",
    "\"Al\" <sip:alice@h:1>;tag=x", "sip:127.0.0.1",                          "sip:+4912345@10.0.0.1:5070?h=v",
};

const char* const kDigestSamples[] = {
    "Digest realm=\"127.0.0.1\", nonce=\"00000001abcdef\", algorithm=MD5, qop=\"auth\"",
    "Digest username=\"alice\", realm=\"r\", nonce=\"n\", uri=\"sip:x\", response=\"abc\", qop=auth, nc=00000001, "
    "cnonce=\"c\", opaque=\"o\"",
    "Digest realm=r,nonce=n,stale=TRUE",
};

const char* const kSdpSamples[] = {
    "v=0\r\no=- 1 1 IN IP4 127.0.0.1\r\ns=-\r\nc=IN IP4 127.0.0.1\r\nt=0 0\r\nm=audio 40000 RTP/AVP 0 8 101\r\n"
    "a=rtpmap:0 PCMU/8000\r\na=rtpmap:101 telephone-event/8000\r\na=fmtp:101 0-15\r\n",
    "v=0\nc=IN IP4 10.0.0.2\nm=audio 5004 RTP/AVP 8\nm=video 5006 RTP/AVP 96\n",
};

const char* const kJsonSamples[] = {
    "{\"version\":7,\"users\":[{\"name\":\"alice\",\"number\":\"100\",\"online\":true,\"address\":\"10.0.0.5\"}]}",
    "{\"users\":[]}",
    "{\"version\":1,\"users\":[{\"name\":\"a\\u00e9\\\"b\",\"number\":\"\"},{\"name\":\"c\"}]}",
};

std::vector<Bytes> samples(const char* const* list, size_t n) {
  std::vector<Bytes> v;
  for (size_t i = 0; i < n; i++) v.push_back(list[i]);
  return v;
}

#define SAMPLES(list) samples(list, sizeof(list) / sizeof(list[0]))

/// Runs check on n mutated inputs of corpus (and on the samples themselves first)
template <typename F>
void fuzz(const std::vector<Bytes>& corpus, int n, F check) {
  Random r(seedFromEnv());
  for (const auto& s : corpus) check(s);
  for (int i = 0; i < n; i++) check(mutate(corpus[r.below(corpus.size())], corpus, r));
}

// ------------------------------------------------------------------ a UDP without a network

/// Delivers the packets queued with push() and keeps what is written (the answers are dropped)
class FeedUdp : public UDP {
 public:
  void push(const Bytes& packet, IPAddress from, uint16_t port) { queue_.push_back({packet, from, port}); }
  size_t sent = 0;

  uint8_t begin(uint16_t) override { return 1; }
  uint8_t beginMulticast(IPAddress, uint16_t) override { return 1; }
  void stop() override {}
  int beginPacket(IPAddress, uint16_t) override { return 1; }
  int beginPacket(const char*, uint16_t) override { return 1; }
  int endPacket() override {
    sent++;
    return 1;
  }
  size_t write(uint8_t) override { return 1; }
  size_t write(const uint8_t*, size_t size) override { return size; }
  int parsePacket() override {
    if (queue_.empty()) {
      current_.data.clear();
      pos_ = 0;
      return 0;
    }
    current_ = queue_.front();
    queue_.pop_front();
    pos_ = 0;
    return static_cast<int>(current_.data.size());
  }
  int available() override { return static_cast<int>(current_.data.size() - pos_); }
  int read() override { return pos_ < current_.data.size() ? static_cast<uint8_t>(current_.data[pos_++]) : -1; }
  int read(unsigned char* buffer, size_t len) override {
    size_t n = 0;
    while (n < len && pos_ < current_.data.size()) buffer[n++] = static_cast<uint8_t>(current_.data[pos_++]);
    return static_cast<int>(n);
  }
  int read(char* buffer, size_t len) override { return read(reinterpret_cast<unsigned char*>(buffer), len); }
  int peek() override { return pos_ < current_.data.size() ? static_cast<uint8_t>(current_.data[pos_]) : -1; }
  void flush() override {}
  IPAddress remoteIP() override { return current_.from; }
  uint16_t remotePort() override { return current_.port; }

 private:
  struct Packet {
    Bytes data;
    IPAddress from;
    uint16_t port = 0;
  };
  std::deque<Packet> queue_;
  Packet current_;
  size_t pos_ = 0;
};

}  // namespace

// ------------------------------------------------------------------ the readers

TEST_CASE(fuzz_sip_message_reader) {
  fuzz(SAMPLES(kSipSamples), iterations(400), [](const Bytes& in) {
    SipMessage m;
    if (!SipMessage::parse(reinterpret_cast<const uint8_t*>(in.data()), in.size(), m)) return;
    // the accessors the server and the client use on every message
    (void)m.callId();
    (void)m.cseqNumber();
    (void)m.cseqMethod();
    (void)m.topViaBranch();
    (void)m.fromTag();
    (void)m.toTag();
    (void)m.fromUri();
    (void)m.toUri();
    (void)m.contactUri();
    (void)m.header("Expires");
    (void)SipSdp::parse(m.body);
    SipMessage again;
    (void)SipMessage::parse(m.serialize(), again);
    if (!m.isRequest) return;
    SipMessage r = SipMessage::makeResponse(m, 200);
    r.addToTag("t");
    (void)r.serialize();
  });
}

TEST_CASE(fuzz_uri_digest_and_sdp_readers) {
  fuzz(SAMPLES(kUriSamples), iterations(400), [](const Bytes& in) {
    const String text = toString(in);
    SipUri u;
    (void)u.parse(text);
    (void)SipUri::fromHeaderValue(text);
    String v;
    (void)sipFindParam(text, "tag", v);
    (void)sipToLong(text, 0);
  });
  fuzz(SAMPLES(kDigestSamples), iterations(400), [](const Bytes& in) {
    const String text = toString(in);
    SipChallenge c;
    SipAuthorization a;
    if (SipDigest::parseChallenge(text, c)) {
      SipCredentials creds;
      creds.username = "alice";
      creds.password = "secret";
      (void)SipDigest::buildAuthorization(creds, c, "REGISTER", "sip:127.0.0.1", 1, "cn");
    }
    if (SipDigest::parseAuthorization(text, a)) {
      (void)SipDigest::computeResponse(a.username, a.realm, "pw", "REGISTER", a.uri, a.nonce, a.qop, a.nc, a.cnonce);
    }
  });
  fuzz(SAMPLES(kSdpSamples), iterations(400), [](const Bytes& in) { (void)SipSdp::parse(toString(in)); });
}

TEST_CASE(fuzz_directory_reader) {
  fuzz(SAMPLES(kJsonSamples), iterations(400), [](const Bytes& in) {
    std::vector<DirectoryUser> users;
    uint32_t version = 0;
    (void)parseDirectory(in.data(), in.size(), users, &version);
  });
}

TEST_CASE(fuzz_rtp_reader) {
  std::vector<Bytes> corpus;
  Bytes rtp(12 + 160, '\0');
  rtp[0] = static_cast<char>(0x80);
  rtp[1] = 0;
  corpus.push_back(rtp);
  rtp[0] = static_cast<char>(0x80 | 0x10 | 0x02);  // extension and CSRCs
  corpus.push_back(rtp);
  fuzz(corpus, iterations(400), [](const Bytes& in) {
    SipRtpHeader h;
    const uint8_t* payload = nullptr;
    size_t payloadLen = 0;
    const uint8_t* data = reinterpret_cast<const uint8_t*>(in.data());
    if (SipRtp::parse(data, in.size(), h, payload, payloadLen) && payloadLen > 0) {
      CHECK(payload >= data && payload + payloadLen <= data + in.size());  // inside the packet
    }
  });
}

// ------------------------------------------------------------------ the endpoints

TEST_CASE(fuzz_server_and_client_with_mutated_packets) {
  FeedUdp serverUdp, clientUdp;
  SipServer server;
  CHECK(server.begin(serverUdp, 5060, "127.0.0.1"));
  server.setAuthRequired(true);
  server.setSelfRegistration(true);
  server.addUser("alice", "alice-secret");
  server.addUser("bob", "bob-secret");
  SipClient client;
  CHECK(client.begin(clientUdp, 5061, IPAddress(127, 0, 0, 1), 5060, "127.0.0.1", "alice", "alice-secret"));
  Random r(seedFromEnv() + 1);
  const std::vector<Bytes> corpus = SAMPLES(kSipSamples);
  const int n = iterations(400);
  for (int i = 0; i < n; i++) {
    const Bytes packet = mutate(corpus[r.below(corpus.size())], corpus, r);
    const IPAddress from(127, 0, 0, 1 + static_cast<uint8_t>(r.below(3)));
    const uint16_t port = static_cast<uint16_t>(5060 + r.below(4));
    serverUdp.push(packet, from, port);
    clientUdp.push(packet, from, port);
    server.loop();
    client.loop();
  }
  // the samples themselves, from the server's address: the client takes them as the server's
  for (const auto& s : corpus) {
    clientUdp.push(s, IPAddress(127, 0, 0, 1), 5060);
    client.loop();
  }
  CHECK(serverUdp.sent > 0);  // the server answered (it did not stop on the first bad packet)
  client.end();
  server.end();
}

TEST_CASE(fuzz_mdns_with_mutated_packets) {
  // a query and an answer, as TinyMDNS writes them: the answer of a responder to a finder's query
  FeedUdp responderUdp, finderUdp;
  TinyMDNS responder(responderUdp, IPAddress(127, 0, 0, 1));
  CHECK(responder.begin("tinysip"));
  CHECK(responder.addService("tinysip", "sip", "udp", 5060));
  CHECK(responder.addServiceTxt("sip", "udp", "number", "101"));
  TinyMDNS finder(finderUdp, IPAddress(127, 0, 0, 1));
  CHECK(finder.begin("tinysip-finder"));
  CHECK(finder.startQueryService("sip", "udp"));

  std::vector<Bytes> corpus;
  // a hand-made query for _sip._udp.local (PTR) and an answer with PTR, SRV, TXT and A records
  const unsigned char query[] = {0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 4, '_', 's', 'i', 'p', 4, '_', 'u', 'd', 'p',
                                 5, 'l', 'o', 'c', 'a', 'l', 0, 0, 12, 0, 1};
  corpus.push_back(Bytes(reinterpret_cast<const char*>(query), sizeof(query)));
  const unsigned char answer[] = {
      0, 0, 0x84, 0, 0, 0, 0, 4, 0, 0, 0, 0,
      // PTR _sip._udp.local -> tinysip._sip._udp.local (compressed)
      4, '_', 's', 'i', 'p', 4, '_', 'u', 'd', 'p', 5, 'l', 'o', 'c', 'a', 'l', 0, 0, 12, 0, 1, 0, 0, 0, 120, 0, 10,
      7, 't', 'i', 'n', 'y', 's', 'i', 'p', 0xC0, 12,
      // SRV tinysip._sip._udp.local -> tinysip.local:5060
      0xC0, 39, 0, 33, 0x80, 1, 0, 0, 0, 120, 0, 16, 0, 0, 0, 0, 0x13, 0xC4, 7, 't', 'i', 'n', 'y', 's', 'i', 'p',
      0xC0, 22,
      // TXT number=101
      0xC0, 39, 0, 16, 0x80, 1, 0, 0, 0, 120, 0, 11, 10, 'n', 'u', 'm', 'b', 'e', 'r', '=', '1', '0', '1',
      // A tinysip.local 127.0.0.1
      0xC0, 67, 0, 1, 0x80, 1, 0, 0, 0, 120, 0, 4, 127, 0, 0, 1};
  corpus.push_back(Bytes(reinterpret_cast<const char*>(answer), sizeof(answer)));

  // the hand-made answer is read as one: the finder sees the server
  finderUdp.push(corpus[1], IPAddress(127, 0, 0, 1), 5353);
  finder.update();
  CHECK(finder.pollQueryService(0) >= 1);

  Random r(seedFromEnv() + 2);
  const int n = iterations(400);
  for (int i = 0; i < n; i++) {
    const Bytes packet = mutate(corpus[r.below(corpus.size())], corpus, r);
    responderUdp.push(packet, IPAddress(127, 0, 0, 2), 5353);
    finderUdp.push(packet, IPAddress(127, 0, 0, 2), 5353);
    responder.update();  // answers the queries
    finder.update();     // keeps the answers
    const int found = finder.pollQueryService(0);
    for (int k = 0; k < found; k++) {
      (void)finder.instanceName(k);
      (void)finder.hostname(k);
      (void)finder.IP(k);
      (void)finder.txt(k, "number");
    }
    if (i % 50 == 0) finder.startQueryService("sip", "udp");  // a new round, as the phones do
  }
  finder.end();
  responder.end();
}
