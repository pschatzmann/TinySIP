#pragma once
// SIP user agent (client): registers an address of record and places / answers
// one audio call at a time (RFC 3261). All signalling goes through the SIP
// server (the registrar / proxy), so the client needs no public address beyond
// the source address the server sees.
//
// Usage (see examples/):
//   SipClient client;
//   client.onCallState([](SipCallState s, const String& peer) { ... });
//   client.begin(udp, 5062, serverIp, 5060, "example.com", "alice", "secret");
//   loop() { client.loop(); }
//   client.call("bob");

#include "TinySIP/SipLogger.h"
#include <stddef.h>
#include <stdint.h>
#include <Arduino.h>
#include <functional>
#include <utility>
#include <vector>

#include "TinySIP/SipConfig.h"
#include "TinySIP/SipDialog.h"
#include "TinySIP/SipDigest.h"
#include "TinySIP/SipDirectory.h"
#include "TinySIP/SipMessage.h"
#include "TinySIP/SipRtp.h"
#include "TinySIP/SipSdp.h"
#include "TinySIP/SipTransaction.h"
#include "TinySIP/SipTransport.h"
#include "TinySIP/SipUri.h"
#include "TinySIP/SipUtil.h"

namespace tinysip {

/**
 * @brief The SIP user agent (RFC 3261) of a phone.
 *
 * It registers with the server, with digest authentication, places, answers,
 * transfers and ends calls, and subscribes to the presence of other users and
 * to the user directory. Call loop() regularly; the callbacks report the
 * registration and the call state.
 */
class SipClient {
 public:
  using CallStateCallback = std::function<void(SipCallState state, const String& peer)>;
  using RegistrationCallback = std::function<void(bool registered, int code)>;
  using PresenceCallback = std::function<void(const String& user, bool open)>;
  /// Decides whether an incoming call may ring: caller is the user of its From header, ip the
  /// address the INVITE came from. false: the call is refused with 403.
  using IncomingFilter = std::function<bool(const String& caller, IPAddress ip)>;
  /// A text message has arrived (MESSAGE, RFC 3428). from is where an answer goes: pass it to
  /// sendMessage() as it is (the user's name with a server, "user@address:port" without one).
  using MessageCallback = std::function<void(const String& from, const String& text)>;
  /// The result of sendMessage(): code 200 or 202 when the message was delivered, else the error
  /// (404 unknown user, 480 not registered, 415, 408 when nobody answered, ...).
  using MessageResultCallback = std::function<void(const String& target, int code)>;

  /// One account of the server's user list: name, number (assigned by the server) and online
  using UserEntry = DirectoryUser;
  using DirectoryCallback = std::function<void(const std::vector<UserEntry>& users)>;

  /// Opens the local SIP socket on localPort and sends the first REGISTER.
  /// domain is the SIP domain (default: the server address); user / password
  /// are the credentials used for the registration and digest authentication.
  /// A user name the server can read in a SIP URI: not empty, and without ; ? < > (they end the
  /// user part, and the server answers 400 Bad Request to the REGISTER)
  /// The host and port of a "user@host[:port]" or "sip:user@host[:port]" target. False if there
  /// is no "@". The port is 5060 when none is given.
  static bool splitTargetHost(String t, String& host, uint16_t& port) {
    if (t.startsWith("sip:")) t = t.substring(4);
    const int at = t.indexOf('@');
    if (at < 0) return false;
    String hp = t.substring(at + 1);
    const int semi = hp.indexOf(';');
    if (semi >= 0) hp = hp.substring(0, semi);
    const int colon = hp.indexOf(':');
    host = colon >= 0 ? hp.substring(0, colon) : hp;
    port = colon >= 0 ? static_cast<uint16_t>(hp.substring(colon + 1).toInt()) : 5060;
    if (port == 0) port = 5060;
    return host.length() > 0;
  }

  /// True when user is a valid SIP user name.
  static bool isValidUserName(const String& user) {
    if (user.length() == 0) return false;
    for (unsigned i = 0; i < user.length(); i++) {
      const char c = user.charAt(i);
      if (c == ';' || c == '?' || c == '<' || c == '>') return false;
    }
    return true;
  }

  /// Starts the client: opens the socket and sends the first REGISTER.
  bool begin(UDP& udp, uint16_t localPort, IPAddress serverIp, uint16_t serverPort,
             const String& domain, const String& user, const String& password) {
    if (!isValidUserName(user)) {
      SIP_LOG_ERROR("SipClient", "user name '" + user + "' is empty or has ; ? < > in it: not started");
      return false;
    }
    if (!transport.begin(udp, localPort)) return false;
    this->localPort = localPort;
    this->serverIp = serverIp;
    this->serverPort = serverPort;
    this->domain = domain.length() ? domain : serverIp.toString();
    this->user = user;
    started = true;
    serverAnswered = false;
    creds.username = user;
    creds.password = password;
    regCallId = sipRandomCallId();
    regTag = sipRandomTag();
    regCSeq = 0;
    registered = false;
    autoRefresh = true;
    directMode = false;
    for (auto& b : buddies) b.used = false;
    dirCallId = sipRandomCallId();
    dirCSeq = 0;
    dirTag = sipRandomTag();
    dirToTag = "";
    dirSubscribed = false;
    dirWanted = false;
    dirAuthTried = false;
    dirLastExpires = TINYSIP_DEFAULT_EXPIRES;
    dirRefreshAt = 0;
    SIP_LOG_INFO("SipClient", "start: " + user + "@" + this->domain + " via " + serverIp.toString() + ":" + String(serverPort));
    registerNow();
    return true;
  }

  /// Stops the socket (no signalling is sent)
  void end() {
    transport.end();
    dialog.reset();
    registered = false;
    started = false;
#if TINYSIP_HAS_AUDIOTOOLS
    rtpMedia.end();
#endif
  }

  /// Address advertised in Contact and SDP (default 127.0.0.1, set it on a device)
  void setLocalAddress(IPAddress ip) { localIp = ip; }

  /// Local RTP port advertised in the SDP
  void setRtpPort(uint16_t port) { rtpPort = port; }

  /// true: when the server does not know this account and offers self-registration (a 403 with
  /// "X-TinySIP-Self-Registration: on"), REGISTER is sent once more with the password given to
  /// begin() in the header "X-TinySIP-Password", and the server creates the account. The password
  /// is sent in plain text, but only then: not with the REGISTER of an account the server knows.
  void setSelfRegistration(bool on) { selfRegistration = on; }

#if TINYSIP_HAS_AUDIOTOOLS
  /// Audio of the call: rtpUdp carries the RTP packets, mic / speaker are
  /// 16 bit mono 8 kHz PCM streams (e.g. an I2S or MiniAudioStream)
  void setAudio(UDP& rtpUdp, Stream& mic, Print& speaker) {
    p_rtpUdp = &rtpUdp;
    p_mic = &mic;
    p_speaker = &speaker;
  }
  /// The RTP media of the calls.
  SipMedia& media() { return rtpMedia; }
#endif

  /// Called with the sample rate of the audio when a call starts its audio (16000 for G.722, else
  /// 8000) and with 8000 when it ends: the microphone and the speaker are set to it.
  void onAudioFormat(std::function<void(uint32_t sampleRate)> cb) { audioFormatCb = cb; }

  /// G.722 (wideband, 16 kHz audio) for the calls: offered first and taken when the other side offers
  /// it. On by default when the library is built with it (TINYSIP_USE_G722); false keeps to G.711.
  void setG722(bool on) {
    if (on && !TINYSIP_USE_G722) SIP_LOG_WARN("SipClient", "G.722 is not built in (TINYSIP_USE_G722)");
    g722 = on && TINYSIP_USE_G722;
  }
  /// True when G.722 is offered and taken (see also isG722Used())
  bool isG722() const { return g722; }

  /// G.722 while the echo cancellation is on (default TINYSIP_G722_WITH_ECHO_CANCELLATION: off on the
  /// boards, where both together are too slow): false offers and takes only G.711 then
  void setG722WithEchoCancellation(bool on) { g722WithEcho = on; }
  /// True when the next call offers and takes G.722: it is on (setG722()), and the echo cancellation is
  /// off or may run with it (setG722WithEchoCancellation())
  bool isG722Used() {
    if (!g722) return false;
#if TINYSIP_HAS_AUDIOTOOLS && TINYSIP_USE_ECHO_CANCELLATION
    if (!g722WithEcho && rtpMedia.isEchoCancellation() && rtpMedia.echoCanceller() != nullptr) return false;
#endif
    return true;
  }

  /// Sets the callback called when the call state changes.
  void onCallState(CallStateCallback cb) { callCb = cb; }
  /// Sets the callback called with each text message that arrives. Without one, a MESSAGE gets 405.
  void onMessage(MessageCallback cb) { messageCb = cb; }
  /// Sets the callback called with the result of each sendMessage().
  void onMessageResult(MessageResultCallback cb) { messageResultCb = cb; }

  /// Sends a text message (MESSAGE, RFC 3428, text/plain). target is what call() takes: a user name
  /// or number (through the server), or "user@address[:port]" (straight to that phone; the only
  /// form without a server). Works during a call too. false when the client is not started, the
  /// target cannot be used, or the text is empty or longer than TINYSIP_MAX_TEXT_BYTES. The result
  /// comes later through onMessageResult().
  bool sendMessage(const String& target, const String& text) {
    if (!transport.isOpen()) {
      SIP_LOG_WARN("SipClient", "message refused: not started");
      return false;
    }
    if (text.length() == 0 || text.length() > TINYSIP_MAX_TEXT_BYTES) {
      SIP_LOG_WARN("SipClient", "message refused: the text is empty or longer than " +
                                    String(TINYSIP_MAX_TEXT_BYTES) + " bytes");
      return false;
    }
    String uri;
    bool direct = false;
    IPAddress ip;
    uint16_t port = 0;
    if (!resolveTarget(target, uri, direct, ip, port)) return false;
    SipMessage req = SipMessage::makeRequest("MESSAGE", uri);
    req.addHeader("From", "<" + myUri() + ">;tag=" + sipRandomTag());
    req.addHeader("To", "<" + uri + ">");
    req.addHeader("Call-ID", sipRandomCallId());
    req.addHeader("CSeq", "1 MESSAGE");
    req.addHeader("Max-Forwards", "70");
    req.addHeader("Content-Type", "text/plain;charset=UTF-8");  // no Contact: MESSAGE makes no dialog
    req.body = text;
    const String branch = sipRandomBranch();
    SipTransaction* tx = direct ? sendTxTo(req, branch, ip, port) : sendTx(req, branch);
    if (!tx) return false;
    if (pendingMessages.size() >= TINYSIP_MAX_TRANSACTIONS) pendingMessages.erase(pendingMessages.begin());
    pendingMessages.push_back({branch, target});
    SIP_LOG_INFO("SipClient", "message to " + target);
    return true;
  }

  /// Sets the check of the incoming calls (e.g. callers in the contacts only); none: every call rings.
  /// The caller's name is what its INVITE says: it is not authenticated.
  void setIncomingFilter(IncomingFilter filter) { incomingFilter = filter; }
  /// Sets the callback called with the result of a REGISTER.
  void onRegistration(RegistrationCallback cb) { regCb = cb; }

  /// Sends a REGISTER now (and keeps the registration refreshed)
  /// Starts without a server: no registration, no presence and no directory. Calls are made
  /// to "user@address" (see call()), and incoming calls are answered as usual. localAddress is
  /// the address of this phone, used in the Contact and SDP.
  bool beginDirect(UDP& udp, uint16_t localPort, IPAddress localAddress, const String& user) {
    if (!isValidUserName(user)) {
      SIP_LOG_ERROR("SipClient", "user name '" + user + "' is empty or has ; ? < > in it: not started");
      return false;
    }
    if (!transport.begin(udp, localPort)) return false;
    this->localPort = localPort;
    this->localIp = localAddress;
    this->serverIp = IPAddress(0, 0, 0, 0);
    this->serverPort = 0;
    this->domain = localAddress.toString();
    this->user = user;
    started = true;
    serverAnswered = false;
    regCallId = sipRandomCallId();
    regTag = sipRandomTag();
    regCSeq = 0;
    registered = false;
    autoRefresh = false;
    directMode = true;
    for (auto& b : buddies) b.used = false;
    dirWanted = false;
    dirSubscribed = false;
    dirAuthTried = false;
    dirLastExpires = TINYSIP_DEFAULT_EXPIRES;
    SIP_LOG_INFO("SipClient", "start without a server: " + user + "@" + domain);
    return true;
  }

  /// True when the phone was started with beginDirect(): there is no server
  bool isDirect() const { return directMode; }

  /// Sends a REGISTER now; false when the client is not started.
  bool registerNow() {
    autoRefresh = true;
    return sendRegister(TINYSIP_DEFAULT_EXPIRES);
  }

  /// Removes the registration
  void unregister() {
    autoRefresh = false;
    unregistering = true;
    sendRegister(0);
  }

  /// True when the server accepted the registration.
  bool isRegistered() const { return registered; }

  /// Starts a call. target is a user name ("bob") or a SIP URI.
  /// Calls a user. A name ("bob") goes through the server. "bob@192.168.1.23" (or
  /// "sip:bob@192.168.1.23:5060") goes straight to that address, without a server; that is the
  /// only way to call when the phone was started with beginDirect().
  bool call(const String& target) {
    if (dialog.isActive() || !transport.isOpen()) {
      SIP_LOG_WARN("SipClient", "call refused: " + String(dialog.isActive() ? "busy" : "not started"));
      return false;
    }
    String uri;
    bool direct = false;
    IPAddress hostIp;
    uint16_t hostPort = 0;
    if (!resolveTarget(target, uri, direct, hostIp, hostPort)) return false;

    dialog.reset();
    dialog.outgoing = true;
    dialog.direct = direct;
    if (direct) {
      dialog.peerIp = hostIp;
      dialog.peerPort = hostPort;
    }
    dialog.callId = sipRandomCallId();
    dialog.localTag = sipRandomTag();
    dialog.localUri = myUri();
    dialog.remoteUri = uri;
    dialog.inviteUri = uri;
    dialog.remoteTarget = uri;
    dialog.localCSeq = 0;
    sendInvite("", "");
    setState(SipCallState::Calling);
    return true;
  }

  /// Accepts the incoming call
  bool answer() {
    if (dialog.state != SipCallState::Incoming) return false;
    if (!dialog.remoteSdp.valid) {
      SIP_LOG_ERROR("SipClient", "incoming call without an audio offer, rejected");
      reject(488);
      return false;
    }
    SipMessage r = SipMessage::makeResponse(dialog.incoming, 200);
    r.addToTag(dialog.localTag);
    r.addHeader("Contact", "<" + myContact() + ">");
    r.addHeader("Content-Type", "application/sdp");
    r.body = SipSdp::answer(localIp.toString(), rtpPort, dialog.remoteSdp.payloadType);
    dialog.okText = r.serialize();
    transport.send(dialog.peerIp, dialog.peerPort, dialog.okText);

    uint32_t now = millis();
    dialog.okPending = true;
    dialog.okInterval = TINYSIP_T1_MS;
    dialog.okNextAt = now + TINYSIP_T1_MS;
    dialog.okDeadline = now + TINYSIP_TRANSACTION_TIMEOUT_MS;
    setState(SipCallState::Connected);
    startMedia();
    return true;
  }

  /// Rejects the incoming call
  bool reject(int code = 603) {
    if (dialog.state != SipCallState::Incoming) return false;
    SipMessage r = SipMessage::makeResponse(dialog.incoming, code);
    r.addToTag(dialog.localTag);
    endedFinalResponse = r.serialize();  // sent again for a late retransmission of the INVITE
    transport.send(dialog.peerIp, dialog.peerPort, endedFinalResponse);
    endCall();
    return true;
  }

  /// Transfers the connected call to another number (blind transfer, RFC 3515): the peer leaves
  /// this call and calls target instead, and this call ends when the peer sends its BYE. Returns
  /// false unless the call is connected.
  bool transfer(const String& target) {
    if (dialog.state != SipCallState::Connected) return false;
    String t = target;
    t.trim();
    String uri = (t.startsWith("sip:") || t.startsWith("sips:")) ? t : "sip:" + t + "@" + domain;
    SipMessage req = SipMessage::makeRequest("REFER", dialog.remoteTarget);
    req.addHeader("From", "<" + dialog.localUri + ">;tag=" + dialog.localTag);
    req.addHeader("To", "<" + dialog.remoteUri + ">;tag=" + dialog.remoteTag);
    req.addHeader("Call-ID", dialog.callId);
    req.addHeader("CSeq", String(++dialog.localCSeq) + " REFER");
    req.addHeader("Refer-To", "<" + uri + ">");
    req.addHeader("Referred-By", "<" + dialog.localUri + ">");
    req.addHeader("Refer-Sub", "false");  // no NOTIFY progress: the peer's BYE ends this call
    sendDialog(req, sipRandomBranch());
    SIP_LOG_INFO("SipClient", "transfer to " + uri);
    return true;
  }

  /// Ends the call: BYE when connected, CANCEL while ringing, decline when incoming
  bool hangup() {
    switch (dialog.state) {
      case SipCallState::Connected:
        sendBye();
        endCall();
        return true;
      case SipCallState::Calling:
      case SipCallState::Ringing:
        if (!dialog.outgoing) return false;
        // the call ends here at once: a peer that does not answer the CANCEL (or is not reachable)
        // must not keep the phone calling. Its late 487 is still acknowledged (onInviteResponse).
        sendCancel();
        cancelledCallId = dialog.callId;
        cancelledInviteUri = dialog.inviteUri;
        endCall();
        return true;
      case SipCallState::Incoming:
        return reject(603);
      default:
        return false;
    }
  }

  /// True once the server has sent any response since begin() (also a 401 or 403): it is there,
  /// even while the registration is not complete
  bool hasServerAnswered() const { return serverAnswered; }

  /// The state of the current call.
  SipCallState callState() const { return dialog.state; }

  /// The other party of the current call (empty when idle)
  String peer() const { return dialog.remoteUri; }

  /// Where the other party of the current call is reached: its Contact address with the port, e.g.
  /// "sip:alice@10.0.0.5:5062" (else its URI). Empty when idle.
  String peerContact() const { return dialog.remoteTarget; }
  /// The Call-ID of the call in progress ("" when there is none)
  String callId() const { return dialog.callId; }

  /// True when the current call goes straight to the peer, without the server
  bool isDirectCall() const { return dialog.direct; }

  /// Remote media description of the current call (valid after the SDP exchange)
  SipSdpInfo remoteMedia() const { return dialog.remoteSdp; }

  /// Processes incoming packets and timers. Call it regularly from loop().
  void loop() {
    if (!started) return;  // begin() failed or was not called: nothing to do
    uint32_t now = millis();
    SipMessage msg;
    IPAddress ip;
    uint16_t port = 0;
    for (int i = 0; i < 16 && transport.receive(msg, ip, port); i++) {
      if (msg.isRequest) {
        onRequest(msg, ip, port);
      } else {
        if (!directMode && ip == serverIp) serverAnswered = true;
        onResponse(msg);
      }
    }
    retransmitRequests(now);
    retransmitOk(now);
    refreshPresence(now);
    refreshDirectory(now);
    if (autoRefresh && sipDue(now, refreshAt)) sendRegister(lastExpires);
    txs.expire(now);
#if TINYSIP_HAS_AUDIOTOOLS
    if (dialog.state == SipCallState::Connected) rtpMedia.loop();
#endif
  }

  // ------------------------------------------------------------ presence

  /// Called with the list of users on each directory NOTIFY (see subscribeDirectory)
  void onDirectory(DirectoryCallback cb) { directoryCb = cb; }

  /// Called when the server has no user directory: it answers the directory SUBSCRIBE with 489
  /// (Bad Event) or 501 (Not Implemented). The subscription is not retried.
  void onDirectoryUnsupported(std::function<void()> cb) { directoryUnsupportedCb = cb; }

  /// Subscribes to the user directory: SUBSCRIBE sip:directory@<domain> with Event: directory and
  /// Accept: application/json. The server sends the list now and on each change, and the
  /// subscription is renewed automatically. Returns false in direct mode (no server). Calling it again
  /// while subscribed changes nothing.
  bool subscribeDirectory() {
    if (directMode) return false;  // the directory needs a server
    dirWanted = true;
    if (sipDue(millis(), dirRefreshAt)) sendDirectorySubscribe(TINYSIP_DEFAULT_EXPIRES);
    return true;
  }

  /// Asks the server for the directory now; it answers with the whole list in a NOTIFY. Returns false
  /// in direct mode.
  bool refreshDirectory() {
    if (directMode) return false;
    dirWanted = true;
    sendDirectorySubscribe(TINYSIP_DEFAULT_EXPIRES);
    return true;
  }

  /// Called with the presence of a subscribed user (open / closed) on each NOTIFY
  void onPresence(PresenceCallback cb) { presenceCb = cb; }

  /// Subscribes to the presence of user (RFC 3856 over RFC 6665). The server
  /// answers with the current state and sends a NOTIFY on each change; the
  /// subscription is renewed automatically. Returns false when the table is full.
  bool subscribe(const String& user) {
    if (directMode) return false;  // presence needs a server
    Buddy* b = findBuddy(user);
    if (!b) {
      for (auto& slot : buddies) {
        if (!slot.used) {
          b = &slot;
          break;
        }
      }
      if (!b) {
        SIP_LOG_ERROR("SipClient", "no free buddy slot for " + user);
        return false;
      }
      b->used = true;
      b->user = user;
      b->callId = sipRandomCallId();
      b->tag = sipRandomTag();
      b->toTag = "";
      b->cseq = 0;
      b->subscribed = false;
      b->open = false;
    }
    sendSubscribe(*b, TINYSIP_DEFAULT_EXPIRES);
    return true;
  }

  /// Ends the subscription to user (the server sends no more NOTIFY for it)
  void unsubscribe(const String& user) {
    Buddy* b = findBuddy(user);
    if (!b) return;
    sendSubscribe(*b, 0);
    b->used = false;
    b->subscribed = false;
  }

  /// true when user is subscribed and the last NOTIFY reported it as open
  bool isPresenceOpen(const String& user) const {
    for (const auto& b : buddies) {
      if (b.used && b.user == user) return b.open;
    }
    return false;
  }

 private:
  // ------------------------------------------------------------ identities

  String myUri() const { return "sip:" + user + "@" + domain; }

  String myContact() const {
    return "sip:" + user + "@" + localIp.toString() + ":" + String(localPort);
  }

  /// The request URI of a call or message target, and whether it goes straight to ip:port (no server,
  /// or an address that is not the server's) instead of to the server. false when it cannot be sent:
  /// without a server, a plain name has no address.
  bool resolveTarget(const String& target, String& uri, bool& direct, IPAddress& ip, uint16_t& port) const {
    String t = target;
    t.trim();
    String host;
    port = 5060;
    const bool hasHost = splitTargetHost(t, host, port);
    const bool ipHost = hasHost && ip.fromString(host.c_str());
    direct = directMode || (ipHost && host != serverIp.toString());
    if (direct && !ipHost) {
      SIP_LOG_WARN("SipClient", "without a server the target needs an address: bob@192.168.1.23");
      return false;
    }
    uri = (t.startsWith("sip:") || t.startsWith("sips:")) ? t : hasHost ? "sip:" + t : "sip:" + t + "@" + domain;
    return true;
  }

  String viaValue(const String& branch) const {
    return "SIP/2.0/UDP " + localIp.toString() + ":" + String(localPort) + ";branch=" + branch +
           ";rport";
  }

  // ---------------------------------------------------------- send helpers

  /// Sends a request to the server as a client transaction (retransmitted over UDP)
  SipTransaction* sendTx(SipMessage& req, const String& branch) {
    return sendTxTo(req, branch, serverIp, serverPort);
  }

  /// A dialog request: straight to the peer in a direct call, else to the server
  SipTransaction* sendDialog(SipMessage& req, const String& branch) {
    return dialog.direct ? sendTxTo(req, branch, dialog.peerIp, dialog.peerPort) : sendTx(req, branch);
  }

  /// Where the requests of the current dialog go: the peer when the call is direct
  IPAddress dialogIp() const { return dialog.direct ? dialog.peerIp : serverIp; }
  uint16_t dialogPort() const { return dialog.direct ? dialog.peerPort : serverPort; }

  SipTransaction* sendTxTo(SipMessage& req, const String& branch, IPAddress ip, uint16_t port) {
    req.prependHeader("Via", viaValue(branch));
    uint32_t now = millis();
    SipTransaction* tx = txs.create(SipTransaction::Client, now);
    if (!tx) return nullptr;
    tx->branch = branch;
    tx->method = req.method;
    tx->ip = ip;
    tx->port = port;
    tx->data = req.serialize();
    SIP_LOG_DEBUG("SipClient", "-> " + req.method + " " + branch);
    tx->retransmit = true;
    tx->interval = TINYSIP_T1_MS;
    tx->nextAt = now + TINYSIP_T1_MS;
    transport.send(ip, port, tx->data);
    return tx;
  }

  void reply(const SipMessage& req, int code, IPAddress ip, uint16_t port) {
    transport.send(ip, port, SipMessage::makeResponse(req, code));
  }

  bool sendRegister(long expires, const String& auth = "", const String& authName = "") {
    if (!started || directMode) return false;  // not started, or no server to register with
    // a new attempt without credentials starts the authentication again; the retry with them keeps the flag
    if (!auth.length()) regAuthTried = false;
    lastExpires = expires;
    refreshAt = millis() + 30000;  // retry after 30 s if there is no answer
    SipMessage req = SipMessage::makeRequest("REGISTER", "sip:" + domain);
    req.addHeader("From", "<" + myUri() + ">;tag=" + regTag);
    req.addHeader("To", "<" + myUri() + ">");
    req.addHeader("Call-ID", regCallId);
    req.addHeader("CSeq", String(++regCSeq) + " REGISTER");
    req.addHeader("Contact", "<" + myContact() + ">;expires=" + String(expires));
    req.addHeader("Expires", String(expires));
    if (auth.length()) req.addHeader(authName, auth);
    if (selfRegistration && offerPassword) req.addHeader("X-TinySIP-Password", creds.password);
    return sendTx(req, sipRandomBranch()) != nullptr;
  }

  void sendInvite(const String& auth, const String& authName) {
    SipMessage req = SipMessage::makeRequest("INVITE", dialog.inviteUri);
    req.addHeader("From", "<" + dialog.localUri + ">;tag=" + dialog.localTag);
    req.addHeader("To", "<" + dialog.remoteUri + ">");
    req.addHeader("Call-ID", dialog.callId);
    dialog.inviteCSeq = ++dialog.localCSeq;
    req.addHeader("CSeq", String(dialog.inviteCSeq) + " INVITE");
    req.addHeader("Contact", "<" + myContact() + ">");
    if (auth.length()) req.addHeader(authName, auth);
    req.addHeader("Content-Type", "application/sdp");
    req.body = SipSdp::offer(localIp.toString(), rtpPort, isG722Used());
    String branch = sipRandomBranch();
    dialog.inviteBranch = branch;
    sendDialog(req, branch);
  }

  /// ACK for a final non-2xx response: same branch as the INVITE (hop by hop)
  void sendNon2xxAck(const SipMessage& response, const String& branch) {
    SipMessage ack = SipMessage::makeRequest("ACK", dialog.inviteUri);
    ack.addHeader("From", "<" + dialog.localUri + ">;tag=" + dialog.localTag);
    ack.addHeader("To", response.header("To"));
    ack.addHeader("Call-ID", dialog.callId);
    ack.addHeader("CSeq", String(dialog.inviteCSeq) + " ACK");
    ack.prependHeader("Via", viaValue(branch));
    transport.send(dialogIp(), dialogPort(), ack);
  }

  /// ACK for the final response of an INVITE that was cancelled: the call has ended already, so
  /// the headers come from the response and the request goes where the INVITE went
  void sendCancelledAck(const SipMessage& response, const SipTransaction& tx) {
    SipMessage ack = SipMessage::makeRequest("ACK", cancelledInviteUri);
    ack.addHeader("From", response.header("From"));
    ack.addHeader("To", response.header("To"));
    ack.addHeader("Call-ID", response.callId());
    String cseq = response.header("CSeq");
    const int space = cseq.indexOf(' ');
    ack.addHeader("CSeq", (space > 0 ? cseq.substring(0, space) : cseq) + " ACK");
    ack.prependHeader("Via", viaValue(tx.branch));
    transport.send(tx.ip, tx.port, ack);
  }

  void sendBye() {
    SipMessage req = SipMessage::makeRequest("BYE", dialog.remoteTarget);
    req.addHeader("From", "<" + dialog.localUri + ">;tag=" + dialog.localTag);
    req.addHeader("To", "<" + dialog.remoteUri + ">;tag=" + dialog.remoteTag);
    req.addHeader("Call-ID", dialog.callId);
    req.addHeader("CSeq", String(++dialog.localCSeq) + " BYE");
    sendDialog(req, sipRandomBranch());
  }

  void sendCancel() {
    SipMessage req = SipMessage::makeRequest("CANCEL", dialog.inviteUri);
    req.addHeader("From", "<" + dialog.localUri + ">;tag=" + dialog.localTag);
    req.addHeader("To", "<" + dialog.remoteUri + ">");
    req.addHeader("Call-ID", dialog.callId);
    req.addHeader("CSeq", String(dialog.inviteCSeq) + " CANCEL");
    sendDialog(req, dialog.inviteBranch);  // CANCEL shares the INVITE's branch
  }

  // ------------------------------------------------------- state handling

  void setState(SipCallState s) {
    dialog.state = s;
    SIP_LOG_INFO("SipClient", String("call ") + sipCallStateName(s) + " " + dialog.remoteUri);
    if (callCb) callCb(s, dialog.remoteUri);
  }

  void endCall() {
    String peer = dialog.remoteUri;
    SIP_LOG_INFO("SipClient", "call ended " + peer);
    stopMedia();
    // an incoming call is remembered: a late retransmission of its INVITE does not ring again
    endedIncomingCallId = dialog.outgoing ? String() : dialog.callId;
    if (dialog.outgoing) endedFinalResponse = String();
    dialog.reset();
    if (callCb) callCb(SipCallState::Idle, peer);
  }

  void startMedia() {
#if TINYSIP_HAS_AUDIOTOOLS
    if (!p_rtpUdp || !dialog.remoteSdp.valid) return;
    IPAddress ip = serverIp;  // the media is normally on the same host as the peer's SIP address
    if (dialog.remoteSdp.address.length()) ip.fromString(dialog.remoteSdp.address.c_str());
    if (p_mic) rtpMedia.setInput(*p_mic);
    if (p_speaker) rtpMedia.setOutput(*p_speaker);
    const int payload = dialog.remoteSdp.payloadType;
    if (audioFormatCb) audioFormatCb(SipSdp::sampleRateOf(payload));  // before the first sample
    if (!rtpMedia.begin(*p_rtpUdp, rtpPort, ip, dialog.remoteSdp.audioPort, payload)) {
      SIP_LOG_ERROR("SipClient", "cannot open the RTP port " + String(rtpPort));
    } else {
      SIP_LOG_INFO("SipClient", "audio to " + ip.toString() + ":" + String(dialog.remoteSdp.audioPort) +
                                    (payload == SipSdp::PT_G722 ? " (G.722)" : payload == SipSdp::PT_PCMA ? " (PCMA)" : " (PCMU)"));
    }
#endif
  }

  void stopMedia() {
#if TINYSIP_HAS_AUDIOTOOLS
    const bool wasActive = rtpMedia.isActive();
    rtpMedia.end();
    if (wasActive && audioFormatCb) audioFormatCb(8000);  // the ringtone's format again
#endif
  }

  static bool challengeOf(const SipMessage& msg, SipChallenge& c, String& authName) {
    String v = msg.header("WWW-Authenticate");
    authName = "Authorization";
    if (v.length() == 0) {
      v = msg.header("Proxy-Authenticate");
      authName = "Proxy-Authorization";
    }
    return v.length() > 0 && SipDigest::parseChallenge(v, c);
  }

  static long expiresOf(const SipMessage& msg, long fallback) {
    long e = sipToLong(msg.header("Expires"), -1);
    String ex;
    if (sipFindParam(msg.header("Contact"), "expires", ex)) e = sipToLong(ex, e);
    return e > 0 ? e : fallback;
  }

  // -------------------------------------------------------- incoming

  void onRequest(SipMessage& req, IPAddress ip, uint16_t port) {
    SIP_LOG_DEBUG("SipClient", "<- " + req.method + " from " + ip.toString() + ":" + String(port));
    if (req.method == "INVITE") {
      onInvite(req, ip, port);
    } else if (req.method == "ACK") {
      if (dialog.okPending && req.callId() == dialog.callId) dialog.okPending = false;
    } else if (req.method == "BYE") {
      if (dialog.isActive() && req.callId() == dialog.callId) {
        reply(req, 200, ip, port);
        endCall();
      } else {
        SIP_LOG_WARN("SipClient", "BYE for an unknown call");
        reply(req, 481, ip, port);
      }
    } else if (req.method == "CANCEL") {
      if (dialog.state == SipCallState::Incoming && req.callId() == dialog.callId) {
        reply(req, 200, ip, port);
        SipMessage r = SipMessage::makeResponse(dialog.incoming, 487);
        r.addToTag(dialog.localTag);
        endedFinalResponse = r.serialize();  // sent again for a late retransmission of the INVITE
        transport.send(dialog.peerIp, dialog.peerPort, endedFinalResponse);
        endCall();
      } else {
        reply(req, 481, ip, port);
      }
    } else if (req.method == "OPTIONS") {
      reply(req, 200, ip, port);
    } else if (req.method == "NOTIFY") {
      onNotify(req, ip, port);
    } else if (req.method == "REFER") {
      onRefer(req, ip, port);
    } else if (req.method == "MESSAGE") {
      onTextMessage(req, ip, port);
    } else {
      SIP_LOG_WARN("SipClient", "unsupported request " + req.method);
      reply(req, 501, ip, port);
    }
  }

  /// A text message (RFC 3428): text/plain is delivered once (a retransmission is answered, not delivered
  /// again), other content gets 415
  void onTextMessage(SipMessage& req, IPAddress ip, uint16_t port) {
    if (!messageCb) {  // nobody takes messages here: the sender learns it at once (405), not later
      SipMessage r = SipMessage::makeResponse(req, 405);
      r.addHeader("Allow", "INVITE, ACK, BYE, CANCEL, OPTIONS, NOTIFY, REFER");
      transport.send(ip, port, r);
      return;
    }
    String type = req.header("Content-Type");
    type.trim();
    type.toLowerCase();
    if (type.length() && !type.startsWith("text/plain")) {
      SIP_LOG_WARN("SipClient", "MESSAGE with " + type + ": 415");
      SipMessage r = SipMessage::makeResponse(req, 415);
      r.addHeader("Accept", "text/plain");
      transport.send(ip, port, r);
      return;
    }
    SipMessage ok = SipMessage::makeResponse(req, 200);
    if (ok.header("To").indexOf("tag=") < 0) ok.addToTag(sipRandomTag());
    transport.send(ip, port, ok);
    const String key = req.callId() + " " + req.header("CSeq");
    for (const auto& k : receivedMessages) {
      if (k == key) return;  // the same message again: our 200 OK was lost
    }
    if (receivedMessages.size() >= 8) receivedMessages.erase(receivedMessages.begin());
    receivedMessages.push_back(key);
    SipUri from;
    const String user = from.parse(req.fromUri()) ? from.user : String();
    // the answer goes where the message came from: through the server, or to the phone's address (the
    // MESSAGE has no Contact, and the From host has no port)
    const bool viaServer = !directMode && ip == serverIp && port == serverPort;
    const String replyTo = viaServer ? user : user + "@" + ip.toString() + ":" + String(port);
    SIP_LOG_INFO("SipClient", "message from " + replyTo);
    if (messageCb) messageCb(replyTo, req.body);
  }

  /// The final answer (or the timeout, code 408) to a message we sent
  void messageDone(const String& branch, int code) {
    for (auto it = pendingMessages.begin(); it != pendingMessages.end(); ++it) {
      if (it->first != branch) continue;
      const String target = it->second;
      pendingMessages.erase(it);
      if (code < 300) {
        SIP_LOG_INFO("SipClient", "message to " + target + " delivered");
      } else {
        SIP_LOG_WARN("SipClient", "message to " + target + " not delivered: " + String(code));
      }
      if (messageResultCb) messageResultCb(target, code);
      return;
    }
  }

  /// REFER in the connected call (the transferor asks us to call another number): we accept it,
  /// end the call with the transferor and call the target
  void onRefer(SipMessage& req, IPAddress ip, uint16_t port) {
    // only the other party of the call may transfer it: the request of the dialog (Call-ID and both
    // tags, RFC 3261 12.2.2), from where the dialog's requests come from (the peer or the server)
    if (dialog.state != SipCallState::Connected || req.callId() != dialog.callId ||
        req.fromTag() != dialog.remoteTag || req.toTag() != dialog.localTag) {
      SIP_LOG_WARN("SipClient", "REFER outside of the call, 481");
      reply(req, 481, ip, port);
      return;
    }
    if (ip != dialogIp()) {
      SIP_LOG_WARN("SipClient", "REFER from " + ip.toString() + ", not from the other party, 403");
      reply(req, 403, ip, port);
      return;
    }
    String target = req.header("Refer-To");
    int lt = target.indexOf('<');
    int gt = target.indexOf('>');
    if (lt >= 0 && gt > lt) target = target.substring(lt + 1, gt);
    target.trim();
    if (!target.startsWith("sip:")) {
      SIP_LOG_WARN("SipClient", "REFER without a sip: target, 400");
      reply(req, 400, ip, port);
      return;
    }
    reply(req, 202, ip, port);
    SIP_LOG_INFO("SipClient", "transferred to " + target);
    sendBye();
    endCall();
    // the transferor has left: if the target cannot be dialed, this party is left without a call
    if (!call(target)) {
      SIP_LOG_ERROR("SipClient", "transfer: cannot call " + target + ", the call is lost");
    }
  }

  void onInvite(SipMessage& req, IPAddress ip, uint16_t port) {
    // A retransmission of the INVITE of the incoming call (the caller has not seen an answer yet:
    // without a server there is no 100 Trying): the last answer is sent again, it is not a new call
    if (dialog.isActive() && !dialog.outgoing && req.callId() == dialog.callId) {
      SIP_LOG_DEBUG("SipClient", "INVITE retransmitted: the answer is sent again");
      if (dialog.state == SipCallState::Incoming) {
        SipMessage ringing = SipMessage::makeResponse(dialog.incoming, 180);
        ringing.addToTag(dialog.localTag);
        ringing.addHeader("Contact", "<" + myContact() + ">");
        transport.send(ip, port, ringing);
      } else if (dialog.okText.length()) {
        transport.send(ip, port, dialog.okText);
      }
      return;
    }
    // ... of an incoming call that has ended (rejected, cancelled or hung up): it does not ring again
    if (!dialog.isActive() && endedIncomingCallId.length() && req.callId() == endedIncomingCallId) {
      SIP_LOG_DEBUG("SipClient", "INVITE of an ended call retransmitted: not a new call");
      if (endedFinalResponse.length()) transport.send(ip, port, endedFinalResponse);
      return;
    }
    endedFinalResponse = String();
    if (dialog.isActive()) {
      SIP_LOG_WARN("SipClient", "second INVITE while busy, 486");
      reply(req, 486, ip, port);  // one call at a time
      return;
    }
    if (incomingFilter) {
      SipUri from;
      const String caller = from.parse(req.fromUri()) ? from.user : String();
      if (!incomingFilter(caller, ip)) {
        SIP_LOG_INFO("SipClient", "call from '" + caller + "' (" + ip.toString() + ") refused, 403");
        SipMessage refused = SipMessage::makeResponse(req, 403);
        refused.addToTag(sipRandomTag());
        // a retransmission of this INVITE gets the same answer (it does not ring)
        endedIncomingCallId = req.callId();
        endedFinalResponse = refused.serialize();
        transport.send(ip, port, endedFinalResponse);
        return;
      }
    }
    dialog.reset();
    dialog.outgoing = false;
    dialog.callId = req.callId();
    dialog.remoteTag = req.fromTag();
    dialog.localTag = sipRandomTag();
    dialog.remoteUri = req.fromUri();
    String toUri = req.toUri();
    dialog.localUri = toUri.length() ? toUri : myUri();
    String contact = req.contactUri();
    dialog.remoteTarget = contact.length() ? contact : dialog.remoteUri;
    dialog.remoteSdp = SipSdp::parse(req.body, isG722Used());
    dialog.incoming = req;
    dialog.peerIp = ip;
    dialog.direct = directMode || ip != serverIp;
    dialog.peerPort = port;
    dialog.localCSeq = 0;

    SipMessage ringing = SipMessage::makeResponse(req, 180);
    ringing.addToTag(dialog.localTag);
    ringing.addHeader("Contact", "<" + myContact() + ">");
    transport.send(ip, port, ringing);
    setState(SipCallState::Incoming);
  }

  // -------------------------------------------------------- responses

  void onResponse(SipMessage& msg) {
    String method = msg.cseqMethod();
    SipTransaction* tx = txs.findClient(msg.topViaBranch(), method);
    SIP_LOG_DEBUG("SipClient", "<- " + String(msg.statusCode) + " " + method);
    if (!tx) {
      SIP_LOG_WARN("SipClient", "response " + String(msg.statusCode) + " " + method + " matches no request");
      return;
    }
    // a final response again for a finished transaction (a duplicate, or the answer to a request
    // that was retransmitted while the first answer was on its way): handled already. INVITE
    // handles it itself (a repeated 200 OK is acknowledged again).
    if (tx->completed && msg.statusCode >= 200 && method != "INVITE") {
      SIP_LOG_DEBUG("SipClient", "repeated " + String(msg.statusCode) + " " + method + " ignored");
      return;
    }
    if (method == "REGISTER") {
      onRegisterResponse(msg, tx);
    } else if (method == "INVITE") {
      onInviteResponse(msg, tx);
    } else if (method == "SUBSCRIBE") {
      if (msg.callId() == dirCallId) {
        onDirectorySubscribeResponse(msg, tx);
      } else {
        onSubscribeResponse(msg, tx);
      }
    } else if (msg.statusCode >= 200) {
      tx->completed = true;  // BYE, CANCEL, MESSAGE
      tx->retransmit = false;
      if (method == "MESSAGE") messageDone(tx->branch, msg.statusCode);
    }
  }

  // ------------------------------------------------------------ presence

  /**
   * @brief A presence subscription to one user.
   *
   * A presence subscription to one user (a buddy) of this client: the dialog
   * identifiers, the CSeq of the subscription, and whether the user is online.
   */
  struct Buddy {
    bool used = false;
    String user;
    String callId;
    String tag;    // our From tag of the subscription
    String toTag;  // the server's tag, from the 200 OK
    uint32_t cseq = 0;
    bool subscribed = false;
    bool open = false;
    uint32_t refreshAt = 0;
    bool authTried = false;
    long lastExpires = TINYSIP_DEFAULT_EXPIRES;
  };

  Buddy* findBuddy(const String& user) {
    for (auto& b : buddies) {
      if (b.used && b.user == user) return &b;
    }
    return nullptr;
  }

  Buddy* findBuddyByCallId(const String& callId) {
    for (auto& b : buddies) {
      if (b.used && b.callId == callId) return &b;
    }
    return nullptr;
  }

  /// SUBSCRIBE for b; expires 0 ends the subscription
  void sendSubscribe(Buddy& b, long expires, const String& auth = "", const String& authName = "") {
    SipMessage req = SipMessage::makeRequest("SUBSCRIBE", "sip:" + b.user + "@" + domain);
    req.addHeader("From", "<" + myUri() + ">;tag=" + b.tag);
    String to = "<sip:" + b.user + "@" + domain + ">";
    if (b.toTag.length()) to += ";tag=" + b.toTag;
    req.addHeader("To", to);
    req.addHeader("Call-ID", b.callId);
    req.addHeader("CSeq", String(++b.cseq) + " SUBSCRIBE");
    req.addHeader("Contact", "<" + myContact() + ">");
    req.addHeader("Event", "presence");
    req.addHeader("Accept", "application/pidf+xml");
    req.addHeader("Expires", String(expires));
    if (auth.length()) {
      req.addHeader(authName, auth);
    } else {
      b.authTried = false;
    }
    b.lastExpires = expires;
    b.refreshAt = millis() + 30000;  // retry after 30 s if there is no answer
    sendTx(req, sipRandomBranch());
  }

  void refreshPresence(uint32_t now) {
    for (auto& b : buddies) {
      if (b.used && sipDue(now, b.refreshAt)) sendSubscribe(b, TINYSIP_DEFAULT_EXPIRES);
    }
  }

  void onSubscribeResponse(SipMessage& msg, SipTransaction* tx) {
    if (msg.statusCode < 200) return;
    tx->completed = true;
    tx->retransmit = false;
    Buddy* b = findBuddyByCallId(msg.callId());
    if (!b) return;  // unsubscribed meanwhile
    SipChallenge ch;
    String authName;
    if ((msg.statusCode == 401 || msg.statusCode == 407) && !b->authTried && challengeOf(msg, ch, authName)) {
      b->authTried = true;
      String auth = SipDigest::buildAuthorization(creds, ch, "SUBSCRIBE", "sip:" + b->user + "@" + domain,
                                                  ++nonceCount, sipRandomTag());
      sendSubscribe(*b, b->lastExpires, auth, authName);
      return;
    }
    if (msg.statusCode == 200) {
      b->authTried = false;
      long granted = expiresOf(msg, TINYSIP_DEFAULT_EXPIRES);
      if (granted == 0) return;
      b->subscribed = true;
      b->toTag = msg.toTag();
      b->refreshAt = millis() + (uint32_t)granted * 500;  // renew at 50 % of the lifetime
      SIP_LOG_INFO("SipClient", "subscribed to " + b->user);
    } else {
      SIP_LOG_WARN("SipClient", "SUBSCRIBE " + b->user + " refused with " + String(msg.statusCode));
      b->used = false;
      b->subscribed = false;
    }
  }

  /// SUBSCRIBE to the directory (expires 0 ends it)
  void sendDirectorySubscribe(long expires, const String& auth = "", const String& authName = "") {
    SipMessage req = SipMessage::makeRequest("SUBSCRIBE", "sip:" + String(kDirectoryUser) + "@" + domain);
    req.addHeader("From", "<" + myUri() + ">;tag=" + dirTag);
    String to = "<sip:" + String(kDirectoryUser) + "@" + domain + ">";
    if (dirToTag.length()) to += ";tag=" + dirToTag;
    req.addHeader("To", to);
    req.addHeader("Call-ID", dirCallId);
    req.addHeader("CSeq", String(++dirCSeq) + " SUBSCRIBE");
    req.addHeader("Contact", "<" + myContact() + ">");
    req.addHeader("Event", "directory");
    req.addHeader("Accept", "application/json");
    req.addHeader("Expires", String(expires));
    if (auth.length()) {
      req.addHeader(authName, auth);
    } else {
      dirAuthTried = false;
    }
    dirLastExpires = expires;
    dirRefreshAt = millis() + 30000;  // retry after 30 s if there is no answer
    sendTx(req, sipRandomBranch());
  }

  /// Renews the directory subscription at 50 % of its lifetime, or retries it after a failure
  void refreshDirectory(uint32_t now) {
    if (dirWanted && sipDue(now, dirRefreshAt)) sendDirectorySubscribe(TINYSIP_DEFAULT_EXPIRES);
  }

  void onDirectorySubscribeResponse(SipMessage& msg, SipTransaction* tx) {
    if (msg.statusCode < 200) return;
    tx->completed = true;
    tx->retransmit = false;
    SipChallenge ch;
    String authName;
    if ((msg.statusCode == 401 || msg.statusCode == 407) && !dirAuthTried &&
        challengeOf(msg, ch, authName)) {
      dirAuthTried = true;
      String auth = SipDigest::buildAuthorization(creds, ch, "SUBSCRIBE",
                                                  "sip:" + String(kDirectoryUser) + "@" + domain,
                                                  ++nonceCount, sipRandomTag());
      sendDirectorySubscribe(dirLastExpires, auth, authName);
      return;
    }
    if (msg.statusCode == 200) {
      dirAuthTried = false;
      long granted = expiresOf(msg, TINYSIP_DEFAULT_EXPIRES);
      if (granted == 0) {
        dirSubscribed = false;
        return;
      }
      dirSubscribed = true;
      dirToTag = msg.toTag();
      dirRefreshAt = millis() + (uint32_t)granted * 500;
      SIP_LOG_INFO("SipClient", "subscribed to the directory");
    } else if (msg.statusCode == 489 || msg.statusCode == 501) {
      SIP_LOG_INFO("SipClient", "the server has no user directory (" + String(msg.statusCode) + ")");
      dirSubscribed = false;
      dirWanted = false;  // no retry: the server does not offer it
      dirToTag = "";
      if (directoryUnsupportedCb) directoryUnsupportedCb();
    } else {
      SIP_LOG_WARN("SipClient", "directory SUBSCRIBE refused with " + String(msg.statusCode));
      dirSubscribed = false;
      dirToTag = "";  // a new dialog next time
      dirRefreshAt = millis() + 30000;
    }
  }

  /// NOTIFY with the directory document: the list goes to onDirectory()
  void onDirectoryNotify(SipMessage& req, IPAddress ip, uint16_t port) {
    if (req.callId() != dirCallId || req.toTag() != dirTag) {
      SIP_LOG_WARN("SipClient", "directory NOTIFY for an unknown subscription");
      reply(req, 481, ip, port);
      return;
    }
    reply(req, 200, ip, port);
    if (req.header("Subscription-State").startsWith("terminated")) {
      SIP_LOG_INFO("SipClient", "directory subscription ended by the server");
      dirSubscribed = false;
      dirToTag = "";
      dirRefreshAt = millis() + 30000;  // subscribe again
    }
    std::vector<UserEntry> users;
    if (!parseDirectory(req.body.c_str(), req.body.length(), users)) {
      SIP_LOG_WARN("SipClient", "directory: the document is not valid JSON");
      return;
    }
    SIP_LOG_INFO("SipClient", "directory updated: " + String((unsigned)users.size()) + " users");
    if (directoryCb) directoryCb(users);
  }

  /// Presence state from the server: the PIDF basic status, and the end of the subscription
  void onNotify(SipMessage& req, IPAddress ip, uint16_t port) {
    if (req.header("Event").startsWith("directory")) {
      onDirectoryNotify(req, ip, port);
      return;
    }
    Buddy* b = findBuddyByCallId(req.callId());
    if (!b || req.toTag() != b->tag) {
      SIP_LOG_WARN("SipClient", "NOTIFY for an unknown subscription");
      reply(req, 481, ip, port);
      return;
    }
    reply(req, 200, ip, port);
    bool open = false;
    bool known = true;
    if (req.body.indexOf("<basic>open</basic>") >= 0) {
      open = true;
    } else if (req.body.indexOf("<basic>closed</basic>") < 0) {
      known = false;
    }
    String user = b->user;
    if (known) b->open = open;
    if (req.header("Subscription-State").startsWith("terminated")) {
      SIP_LOG_INFO("SipClient", "subscription to " + user + " ended by the server");
      b->used = false;
      b->subscribed = false;
    }
    if (known && presenceCb) presenceCb(user, open);
  }

  void onRegisterResponse(SipMessage& msg, SipTransaction* tx) {
    if (msg.statusCode < 200) return;
    // a final response again (a duplicate, or the answer to a retransmission): handled already.
    // A repeated 401 would otherwise end the registration with "failed" while the next REGISTER
    // with the credentials is on its way.
    if (tx->completed) return;
    tx->completed = true;
    tx->retransmit = false;
    uint32_t now = millis();

    if (msg.statusCode == 200) {
      regAuthTried = false;
      offerPassword = false;  // the account exists now: the password is not sent again
      if (unregistering) {
        unregistering = false;
        registered = false;
        if (regCb) regCb(false, 200);
      } else {
        long granted = expiresOf(msg, TINYSIP_DEFAULT_EXPIRES);
        registered = true;
        SIP_LOG_INFO("SipClient", "registered, refresh in " + String(granted * 800) + " ms");
        refreshAt = now + (uint32_t)granted * 800;  // refresh at 80 % of the lifetime
        if (regCb) regCb(true, 200);
      }
      return;
    }
    SipChallenge ch;
    String authName;
    if ((msg.statusCode == 401 || msg.statusCode == 407) && !regAuthTried &&
        challengeOf(msg, ch, authName)) {
      regAuthTried = true;
      String auth = SipDigest::buildAuthorization(creds, ch, "REGISTER", "sip:" + domain,
                                                  ++nonceCount, sipRandomTag());
      sendRegister(lastExpires, auth, authName);
      return;
    }
    // the server does not know this account and offers self-registration: register again, once,
    // with the password, so that the server creates the account
    if (msg.statusCode == 403 && selfRegistration && !offerPassword && !unregistering &&
        msg.header("X-TinySIP-Self-Registration").equalsIgnoreCase("on")) {
      SIP_LOG_INFO("SipClient", "unknown account: self-registration with the password");
      offerPassword = true;
      sendRegister(lastExpires);
      return;
    }
    offerPassword = false;
    registered = false;
    unregistering = false;
    refreshAt = now + 30000;
    SIP_LOG_ERROR("SipClient", "registration failed: " + String(msg.statusCode) + " " + msg.reason);
    if (regCb) regCb(false, msg.statusCode);
  }

  void onInviteResponse(SipMessage& msg, SipTransaction* tx) {
    int code = msg.statusCode;
    if (code < 200) {
      tx->retransmit = false;
      if ((code == 180 || code == 183) && dialog.state == SipCallState::Calling) {
        setState(SipCallState::Ringing);
      }
      return;
    }

    if (code < 300) {
      if (msg.callId() != dialog.callId) return;
      if (tx->completed) {  // the 2xx is repeated: our ACK got lost, send it again
        if (dialog.state == SipCallState::Connected && dialog.ackText.length()) {
          transport.send(dialogIp(), dialogPort(), dialog.ackText);
        }
        return;
      }
      if (dialog.state != SipCallState::Calling && dialog.state != SipCallState::Ringing) return;
      tx->completed = true;
      tx->retransmit = false;
      dialog.remoteTag = msg.toTag();
      String target = msg.contactUri();
      dialog.remoteTarget = target.length() ? target : dialog.inviteUri;
      dialog.remoteSdp = SipSdp::parse(msg.body, isG722Used());

      SipMessage ack = SipMessage::makeRequest("ACK", dialog.remoteTarget);
      ack.addHeader("From", "<" + dialog.localUri + ">;tag=" + dialog.localTag);
      ack.addHeader("To", "<" + dialog.remoteUri + ">;tag=" + dialog.remoteTag);
      ack.addHeader("Call-ID", dialog.callId);
      ack.addHeader("CSeq", String(dialog.inviteCSeq) + " ACK");
      ack.prependHeader("Via", viaValue(sipRandomBranch()));
      dialog.ackText = ack.serialize();
      transport.send(dialogIp(), dialogPort(), dialog.ackText);

      setState(SipCallState::Connected);
      startMedia();
      return;
    }

    // final failure
    tx->completed = true;
    tx->retransmit = false;
    if (msg.callId() != dialog.callId && msg.callId() == cancelledCallId) {
      sendCancelledAck(msg, *tx);  // the 487 of a call that was ended with CANCEL
      return;
    }
    if (tx->branch != dialog.inviteBranch || msg.callId() != dialog.callId) return;
    SipChallenge ch;
    String authName;
    if ((code == 401 || code == 407) && !dialog.authTried && challengeOf(msg, ch, authName)) {
      sendNon2xxAck(msg, tx->branch);
      dialog.authTried = true;
      String auth = SipDigest::buildAuthorization(creds, ch, "INVITE", dialog.inviteUri,
                                                  ++nonceCount, sipRandomTag());
      sendInvite(auth, authName);
      return;
    }
    sendNon2xxAck(msg, tx->branch);
    endCall();
  }

  // ----------------------------------------------------------- timers

  /// Doubles a retransmission interval, capped at T2
  static uint32_t backoff(uint32_t interval) {
    uint32_t next = interval * 2;
    return next > (uint32_t)TINYSIP_T2_MS ? (uint32_t)TINYSIP_T2_MS : next;
  }

  void retransmitRequests(uint32_t now) {
    for (auto& tx : txs.entries) {
      if (tx.role != SipTransaction::Client || !tx.retransmit || tx.completed) continue;
      // the timeout first: the table frees the entry at its deadline (txs.expire() after this), and the
      // next retransmission may be due only after it (T2 = 4 s steps)
      if (sipDue(now, tx.deadline)) {
        tx.retransmit = false;
        tx.completed = true;
        onTimeout(tx, now);
        continue;
      }
      if (!sipDue(now, tx.nextAt)) continue;
      transport.send(tx.ip, tx.port, tx.data);
      tx.interval = backoff(tx.interval);
      tx.nextAt = now + tx.interval;
    }
  }

  void onTimeout(SipTransaction& tx, uint32_t now) {
    SIP_LOG_ERROR("SipClient", "no answer to " + tx.method + " (transaction timeout)");
    if (tx.method == "REGISTER") {
      registered = false;
      unregistering = false;
      refreshAt = now + 30000;
      if (regCb) regCb(false, 408);
    } else if (tx.method == "INVITE" && tx.branch == dialog.inviteBranch) {
      endCall();
    } else if (tx.method == "MESSAGE") {
      messageDone(tx.branch, 408);
    }
  }

  void retransmitOk(uint32_t now) {
    if (!dialog.okPending || !sipDue(now, dialog.okNextAt)) return;
    if (sipDue(now, dialog.okDeadline)) {  // no ACK: give up
      dialog.okPending = false;
      endCall();
      return;
    }
    transport.send(dialog.peerIp, dialog.peerPort, dialog.okText);
    dialog.okInterval = backoff(dialog.okInterval);
    dialog.okNextAt = now + dialog.okInterval;
  }

  // ----------------------------------------------------------- members

  SipTransport transport;
  SipTransactionTable txs;
  SipDialog dialog;

  IPAddress serverIp;
  uint16_t serverPort = TINYSIP_DEFAULT_PORT;
  IPAddress localIp = IPAddress(127, 0, 0, 1);
  uint16_t localPort = 0;
  uint16_t rtpPort = 10000;
  String domain;
  String user;
  SipCredentials creds;
  bool selfRegistration = true;  // on by default: an unknown account is created (see setSelfRegistration)
  bool serverAnswered = false;   // a response came from the server since begin()
  bool offerPassword = false;    // the server asked for the password (self-registration): sent with REGISTER

  // registration
  String regCallId;
  String regTag;
  long regCSeq = 0;
  long lastExpires = TINYSIP_DEFAULT_EXPIRES;
  bool registered = false;
  bool directMode = false;  // beginDirect(): no server
  bool started = false;     // begin() or beginDirect() succeeded and end() has not been called
  bool unregistering = false;
  bool autoRefresh = true;
  bool regAuthTried = false;
  uint32_t refreshAt = 0;
  uint32_t nonceCount = 0;

  CallStateCallback callCb;
  IncomingFilter incomingFilter;
  MessageCallback messageCb;
  MessageResultCallback messageResultCb;
  std::vector<std::pair<String, String>> pendingMessages;  // the messages sent: branch and target
  std::vector<String> receivedMessages;  // Call-ID and CSeq of the last messages received (duplicates)
  String endedIncomingCallId;  // the last incoming call that ended: a retransmitted INVITE of it is not a new call
  String endedFinalResponse;   // the final response it got (603, 487), sent again for such a retransmission
  String cancelledCallId;     // the last call ended with CANCEL: its late final response is acknowledged
  String cancelledInviteUri;  // the Request-URI of that INVITE (for the ACK)
  RegistrationCallback regCb;
  PresenceCallback presenceCb;
  DirectoryCallback directoryCb;
  std::function<void()> directoryUnsupportedCb;
  String dirCallId;
  long dirCSeq = 0;
  String dirTag;       // our From tag of the directory subscription
  String dirToTag;     // the server's tag, from the 200 OK
  uint32_t dirRefreshAt = 0;
  bool dirSubscribed = false;
  bool dirWanted = false;  // subscribeDirectory() was called: keep the subscription
  bool dirAuthTried = false;
  long dirLastExpires = TINYSIP_DEFAULT_EXPIRES;
  Buddy buddies[TINYSIP_MAX_BUDDIES];

  std::function<void(uint32_t)> audioFormatCb;
  bool g722 = TINYSIP_USE_G722;  // offer and take G.722 (setG722)
  bool g722WithEcho = TINYSIP_G722_WITH_ECHO_CANCELLATION;  // setG722WithEchoCancellation()
#if TINYSIP_HAS_AUDIOTOOLS
  SipMedia rtpMedia;
  UDP* p_rtpUdp = nullptr;
  Stream* p_mic = nullptr;
  Print* p_speaker = nullptr;
#endif
};

}  // namespace tinysip
