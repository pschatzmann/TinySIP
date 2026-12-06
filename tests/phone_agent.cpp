// A scriptable phone for the call tests over the network (tests/call_scenarios.py): a SipClient that
// takes commands on stdin and prints its events on stdout, one per line.
//
// Commands:  call <target> | answer | reject | hangup | state | media | quit
// Events:    READY | REG ok|fail <code> | STATE <idle|calling|ringing|incoming|connected> <peer> | ERR <text>
//            MEDIA pt=<payload type> rate=<Hz> sent=<n> received=<n> lost=<n> late=<n> dropped=<n>
//                  heard=<ms of audio played> level=<rms of it>   (the answer to media)
//
// Environment:
//   AGENT_USER, AGENT_PASSWORD   the account (the password is not used without a server)
//   AGENT_PORT                   the local SIP port (default 5070)
//   AGENT_SERVER                 the server as ip:port; empty = direct calls between the phones
//   AGENT_LOCAL_IP               the address this phone tells the others (default: the WiFi address)
//   AGENT_LOOP_DELAY_MS          a delay in each loop, as a slow device has (default 1)
//   AGENT_AUDIO                  1: the calls have audio: a 440 Hz tone is sent in real time, and what
//                                comes in is counted (the media command reports it)
//   AGENT_RTP_PORT               the local RTP port (two agents on one computer need two)
//   AGENT_G722                   0: G.711 only (default: G.722 when the library has it)

#include <WiFiUdp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <math.h>
#include <string>

#include "TinySIP.h"

using namespace tinysip;

namespace {

std::string env(const char* name, const char* fallback) {
  const char* value = getenv(name);
  return value ? std::string(value) : std::string(fallback);
}

void emit(const String& line) {
  printf("%s\n", line.c_str());
  fflush(stdout);
}

// one line from stdin when there is one (without blocking); false at the end of the input
bool readLine(std::string& buffer, std::string& line, bool& eof) {
  struct pollfd pfd = {0, POLLIN, 0};
  while (poll(&pfd, 1, 0) > 0 && (pfd.revents & (POLLIN | POLLHUP))) {
    char c;
    const ssize_t n = read(0, &c, 1);
    if (n <= 0) {
      eof = true;
      return false;
    }
    if (c == '\n') {
      line = buffer;
      buffer.clear();
      return true;
    }
    if (c != '\r') buffer += c;
  }
  return false;
}

// A microphone that gives a 440 Hz tone in real time at the rate of the call
class ToneMic : public Stream {
 public:
  void setRate(uint32_t r) {
    rate = r;
    start = millis();
    given = 0;
    high = false;
  }
  int available() override {
    const uint64_t due = static_cast<uint64_t>(millis() - start) * rate / 1000;
    return due > given ? static_cast<int>((due - given) * 2) : 0;
  }
  // the bytes of the samples, low byte first (Stream::readBytes reads them one by one)
  int read() override {
    if (available() <= 0) return -1;
    const int16_t v = static_cast<int16_t>(6000 * sin(2 * M_PI * 440.0 * given / rate));
    const uint8_t b = high ? static_cast<uint8_t>((v >> 8) & 0xFF) : static_cast<uint8_t>(v & 0xFF);
    if (high) given++;
    high = !high;
    return b;
  }
  int peek() override { return -1; }
  size_t write(uint8_t) override { return 0; }

 private:
  uint32_t rate = 8000;
  uint32_t start = 0;
  uint64_t given = 0;
  bool high = false;
};

// A speaker that counts what is played and its level
class CountingSpeaker : public Print {
 public:
  size_t write(uint8_t) override { return 1; }
  size_t write(const uint8_t* buf, size_t n) override {
    const int16_t* s = reinterpret_cast<const int16_t*>(buf);
    for (size_t i = 0; i < n / 2; i++) energy += static_cast<double>(s[i]) * s[i];
    samples += n / 2;
    return n;
  }
  double samples = 0;
  double energy = 0;
};

}  // namespace

int main() {
  SipLogger::logger.setLevel(getenv("AGENT_LOG") ? SipLogLevel::Debug : SipLogLevel::Off);
  const String user = env("AGENT_USER", "alice").c_str();
  const String password = env("AGENT_PASSWORD", "").c_str();
  const uint16_t port = static_cast<uint16_t>(atoi(env("AGENT_PORT", "5070").c_str()));
  const std::string server = env("AGENT_SERVER", "");
  const uint32_t loopDelay = static_cast<uint32_t>(atoi(env("AGENT_LOOP_DELAY_MS", "1").c_str()));
  IPAddress local = WiFi.localIP();
  const std::string localText = env("AGENT_LOCAL_IP", "");
  if (!localText.empty()) local.fromString(localText.c_str());

  WiFiUDP udp;
  SipClient client;
  client.setLocalAddress(local);
  if (env("AGENT_G722", "1") == "0") client.setG722(false);
  if (getenv("AGENT_RTP_PORT")) client.setRtpPort(static_cast<uint16_t>(atoi(getenv("AGENT_RTP_PORT"))));
#if TINYSIP_HAS_AUDIOTOOLS
  WiFiUDP rtpUdp;
  ToneMic mic;
  CountingSpeaker speaker;
  uint32_t rate = 8000;
  if (env("AGENT_AUDIO", "0") == "1") {
    client.setAudio(rtpUdp, mic, speaker);
    client.onAudioFormat([&](uint32_t r) {
      rate = r;
      mic.setRate(r);
    });
  }
#endif
  client.onRegistration([](bool ok, int code) { emit(String("REG ") + (ok ? "ok " : "fail ") + String(code)); });
  client.onCallState(
      [](SipCallState s, const String& peer) { emit(String("STATE ") + sipCallStateName(s) + " " + peer); });

  bool started = false;
  if (server.empty()) {
    started = client.beginDirect(udp, port, local, user);
  } else {
    const size_t colon = server.find(':');
    IPAddress serverIp;
    serverIp.fromString(server.substr(0, colon).c_str());
    const uint16_t serverPort =
        colon == std::string::npos ? TINYSIP_DEFAULT_PORT : static_cast<uint16_t>(atoi(server.c_str() + colon + 1));
    started = client.begin(udp, port, serverIp, serverPort, serverIp.toString(), user, password);
  }
  if (!started) {
    emit("ERR cannot start");
    return 1;
  }
  emit("READY " + local.toString() + ":" + String(port));

  std::string buffer, line;
  bool eof = false;
  while (!eof) {
    client.loop();
    while (readLine(buffer, line, eof)) {
      const size_t space = line.find(' ');
      const std::string cmd = line.substr(0, space);
      const std::string arg = space == std::string::npos ? "" : line.substr(space + 1);
      bool ok = true;
      if (cmd == "call") {
        ok = client.call(arg.c_str());
      } else if (cmd == "answer") {
        ok = client.answer();
      } else if (cmd == "reject") {
        ok = client.reject();
      } else if (cmd == "hangup") {
        ok = client.hangup();
      } else if (cmd == "media") {
#if TINYSIP_HAS_AUDIOTOOLS
        const SipMedia& m = client.media();
        const double level = speaker.samples > 0 ? sqrt(speaker.energy / speaker.samples) : 0;
        emit(String("MEDIA pt=") + String((int)client.remoteMedia().payloadType) + " rate=" + String(rate) +
             " sent=" + String(m.packetsSent()) + " received=" + String(m.packetsReceived()) +
             " lost=" + String(m.jitterBuffer().lost()) + " late=" + String(m.jitterBuffer().late()) +
             " dropped=" + String(m.jitterBuffer().dropped()) +
             " heard=" + String((long)(speaker.samples * 1000 / rate)) + " level=" + String((long)level));
#else
        emit("ERR no audio in this build");
#endif
      } else if (cmd == "state") {
        emit(String("STATE ") + sipCallStateName(client.callState()) + " " + client.peer());
      } else if (cmd == "quit") {
        eof = true;
      } else if (!cmd.empty()) {
        emit(String("ERR unknown command ") + cmd.c_str());
      }
      if (!ok) emit(String("ERR ") + cmd.c_str() + " refused");
    }
    delay(loopDelay);
  }
  client.end();
  return 0;
}
