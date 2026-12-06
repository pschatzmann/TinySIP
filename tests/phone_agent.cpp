// A scriptable phone for the call tests over the network (tests/call_scenarios.py): a SipClient that
// takes commands on stdin and prints its events on stdout, one per line.
//
// Commands:  call <target> | answer | reject | hangup | state | quit
// Events:    READY | REG ok|fail <code> | STATE <idle|calling|ringing|incoming|connected> <peer> | ERR <text>
//
// Environment:
//   AGENT_USER, AGENT_PASSWORD   the account (the password is not used without a server)
//   AGENT_PORT                   the local SIP port (default 5070)
//   AGENT_SERVER                 the server as ip:port; empty = direct calls between the phones
//   AGENT_LOCAL_IP               the address this phone tells the others (default: the WiFi address)
//   AGENT_LOOP_DELAY_MS          a delay in each loop, as a slow device has (default 1)

#include <WiFiUdp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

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
