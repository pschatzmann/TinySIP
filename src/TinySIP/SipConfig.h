#pragma once

// Compile time configuration of TinySIP. Every value can be overridden with a
// -D define (or a #define before including TinySIP.h).

// Largest SIP datagram we accept / produce (UDP payload)
#ifndef TINYSIP_MAX_MESSAGE_SIZE
#define TINYSIP_MAX_MESSAGE_SIZE 1500
#endif

// Max number of headers (all names together) in one message
#ifndef TINYSIP_MAX_HEADERS
#define TINYSIP_MAX_HEADERS 32
#endif

// Server: number of registered contacts (bindings)
#ifndef TINYSIP_MAX_BINDINGS
#define TINYSIP_MAX_BINDINGS 16
#endif

// Server: number of users with a password
#ifndef TINYSIP_MAX_USERS
#define TINYSIP_MAX_USERS 100
#endif

// Server: auto reply: seconds without a key press before the call goes to the receptionist
#ifndef TINYSIP_IVR_TIMEOUT_MS
#define TINYSIP_IVR_TIMEOUT_MS 10000
#endif

// Server: auto reply: time for the callee to answer before the call is ended
#ifndef TINYSIP_IVR_CONNECT_MS
#define TINYSIP_IVR_CONNECT_MS 30000
#endif

// Server: number of calls forwarded to the trunk that wait for a digest challenge answer
#ifndef TINYSIP_MAX_TRUNK_CALLS
#define TINYSIP_MAX_TRUNK_CALLS 4
#endif

// Server: number of presence subscriptions (watchers)
#ifndef TINYSIP_MAX_SUBSCRIPTIONS
#define TINYSIP_MAX_SUBSCRIPTIONS 16
#endif

// Client: number of users whose presence is subscribed (buddies)
#ifndef TINYSIP_MAX_BUDDIES
#define TINYSIP_MAX_BUDDIES 8
#endif

// Number of concurrently tracked transactions (client and server side). A call through the server
// takes a few (INVITE, CANCEL, BYE, the NOTIFYs); a finished one is kept TINYSIP_TRANSACTION_LINGER_MS.
#ifndef TINYSIP_MAX_TRANSACTIONS
#define TINYSIP_MAX_TRANSACTIONS 32
#endif

// RFC 3261 timers
#ifndef TINYSIP_T1_MS
#define TINYSIP_T1_MS 500
#endif
#ifndef TINYSIP_T2_MS
#define TINYSIP_T2_MS 4000
#endif
// Transaction timeout (Timer B/F/H: 64 * T1)
#ifndef TINYSIP_TRANSACTION_TIMEOUT_MS
#define TINYSIP_TRANSACTION_TIMEOUT_MS (64 * TINYSIP_T1_MS)
#endif

// Server: how long a forwarded INVITE stays open after a provisional response (180 Ringing), Timer C of
// RFC 3261 (more than 3 minutes): each provisional response starts it again. Without it the
// transaction would end after TINYSIP_TRANSACTION_TIMEOUT_MS and a call answered later would be lost.
#ifndef TINYSIP_INVITE_TIMEOUT_MS
#define TINYSIP_INVITE_TIMEOUT_MS 185000UL
#endif

// How long a transaction is kept once its final response is there (Timer K / T4 of RFC 3261 for UDP):
// long enough to answer the retransmissions of that response, then the entry is free for new calls
#ifndef TINYSIP_TRANSACTION_LINGER_MS
#define TINYSIP_TRANSACTION_LINGER_MS 5000
#endif

#ifndef TINYSIP_DEFAULT_PORT
#define TINYSIP_DEFAULT_PORT 5060
#endif

// Registration lifetime requested by the client (seconds)
#ifndef TINYSIP_DEFAULT_EXPIRES
#define TINYSIP_DEFAULT_EXPIRES 3600
#endif

// Text messages (MESSAGE, RFC 3428): the longest text in bytes. The request, headers included, must fit
// one datagram of TINYSIP_MAX_MESSAGE_SIZE; RFC 3428 asks for less than 1300 bytes over UDP.
#ifndef TINYSIP_MAX_TEXT_BYTES
#define TINYSIP_MAX_TEXT_BYTES 800
#endif

// Server: text messages kept for users that are not registered (delivered when they register). A full
// store answers 480 to the next message. They are kept in the server's SipMessageStore: in RAM by default,
// or in a JSON file (SipFileMessageStore).
#ifndef TINYSIP_MAX_STORED_MESSAGES
#define TINYSIP_MAX_STORED_MESSAGES 16
#endif

// Stored text messages on their way to their users at the same time (one per user): each holds the
// request until the phone answers it.
#ifndef TINYSIP_MAX_MESSAGE_DELIVERIES
#define TINYSIP_MAX_MESSAGE_DELIVERIES 4
#endif

// Server: how long a digest nonce stays valid (ms)
#ifndef TINYSIP_NONCE_LIFETIME_MS
#define TINYSIP_NONCE_LIFETIME_MS 300000UL
#endif

// Server: the digest realm (SipServer::setRealm() changes it). The server keeps HA1 =
// MD5(user:realm:password) instead of the passwords, so the saved accounts are valid only for this
// realm: it is a fixed name, not the server's address (which DHCP may change).
#ifndef TINYSIP_REALM
#define TINYSIP_REALM "tinysip"
#endif

// JSON (TinyJSON): longest user name or password that loadUsers() accepts
#ifndef TINYSIP_JSON_TEXT_MAX
#define TINYSIP_JSON_TEXT_MAX 64
#endif

// Logging: the default level of the SIP log (SipLogger.h, setLevel() changes it at run time):
// 0 = off, 1 = error, 2 = warn, 3 = info, 4 = debug, 5 = trace (the values of SipLogLevel)
#ifndef TINYSIP_LOG_LEVEL
#define TINYSIP_LOG_LEVEL 3  // Info
#endif

// Telephone (client/Telephone.h): the local SIP port of the phone
#ifndef TINYSIP_TELEPHONE_LOCAL_PORT
#define TINYSIP_TELEPHONE_LOCAL_PORT 5062
#endif

// Telephone: how often the phones on the network are asked (ms, 500 to 3600000). A shorter interval
// finds the phones sooner but costs traffic: every phone answers every query.
#ifndef TINYSIP_DISCOVERY_INTERVAL_MS
#define TINYSIP_DISCOVERY_INTERVAL_MS 2000
#endif

// Telephone GUI: how long the phone looks for the SIP server by mDNS (ms) when the settings have no
// server address. A server answers a query within about 120 ms (RFC 6762), so this leaves room for
// several queries and a lost packet. When no server answers, the phones call each other directly.
#ifndef TINYSIP_SERVER_DISCOVERY_MS
#define TINYSIP_SERVER_DISCOVERY_MS 3000
#endif

// Telephone GUI: how long the phone waits for the first answer of the SIP server it registers with
// (ms). A server that does not answer at all in this time (REGISTER is sent again at 0.5, 1 and 2 s)
// is taken as not there: the phones call each other directly. Any answer, also a refused password,
// keeps the server.
#ifndef TINYSIP_SERVER_CONNECT_MS
#define TINYSIP_SERVER_CONNECT_MS 5000
#endif

#ifndef TINYSIP_USE_AUDIOTOOLS
#define TINYSIP_USE_AUDIOTOOLS 1
#endif

// G.722 wideband audio (16 kHz) for the calls: needs codec-g722 (https://github.com/pschatzmann/codec-g722,
// the library libg722) and TINYSIP_USE_AUDIOTOOLS. With it the phones offer G.722 first and G.711
// after it, and use it when the other side takes it; the audio of such a call is 16 kHz. Default off,
// so the library does not need codec-g722; the CMake build turns it on when it finds codec-g722.
#ifndef TINYSIP_USE_G722
#define TINYSIP_USE_G722 0
#endif

// Echo cancellation of the calls (SipEchoCanceller: the MDF canceller of arduino-audio-tools), for a
// phone whose speaker is close to its microphone. Built in with TINYSIP_USE_AUDIOTOOLS; it runs only
// when turned on (SipMedia::setEchoCancellation, the Echo cancellation setting of the telephone).
// It needs about 55 KB (G.711) or 95 KB (G.722) during a call (PSRAM on an ESP32). 0 leaves it out.
#ifndef TINYSIP_USE_ECHO_CANCELLATION
#define TINYSIP_USE_ECHO_CANCELLATION 1
#endif

// The echo the canceller covers, in ms: the delay of the speaker's and the microphone's buffers and the
// room. Its CPU time and memory grow with it: on an ESP32-S3 at 240 MHz 128 ms take about 26 % of a core
// in a G.711 call and 63 % in a G.722 call; 64 ms about half of that.
#ifndef TINYSIP_ECHO_TAIL_MS
#define TINYSIP_ECHO_TAIL_MS 128
#endif
