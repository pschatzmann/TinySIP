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

// Server: a stored text message older than this (seconds) is dropped instead of delivered. 0 keeps the
// messages until they are delivered. Needs the clock (SipClock): without it nothing expires.
#ifndef TINYSIP_STORED_MESSAGE_MAX_AGE_S
#define TINYSIP_STORED_MESSAGE_MAX_AGE_S (7UL * 24UL * 3600UL)
#endif

// The NTP server of the clock (SipClock: the times of the text messages). "" leaves the clock to the
// sketch (configTime()) or the host.
#ifndef TINYSIP_NTP_SERVER
#define TINYSIP_NTP_SERVER "pool.ntp.org"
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

// Echo cancellation of the calls, for a phone whose speaker is close to its microphone. Built in with
// TINYSIP_USE_AUDIOTOOLS. There is no default canceller: the sketch defines one (SipEchoCanceller, the
// MDF canceller of arduino-audio-tools with the sketch's FFT, or SipLMSEchoCanceller.h) and sets it with
// SipMedia::setEchoCanceller; it runs when turned on (SipMedia::setEchoCancellation, the Echo cancel
// setting of the telephone). MDF needs about 70 KB (G.711) or 115 KB (G.722) during a call (PSRAM on an
// ESP32). 0 leaves it out.
// See docs/echo-cancellation.md.
#ifndef TINYSIP_USE_ECHO_CANCELLATION
#define TINYSIP_USE_ECHO_CANCELLATION 1
#endif

// The echo the canceller covers, in ms: the delay of the speaker's and the microphone's buffers and the
// room (SipEchoCanceller, MDF). Its CPU time and memory grow with it: on an ESP32-S3 at 240 MHz 128 ms take
// about 19 % of a core in a G.711 call and 43 % in a G.722 call (with esp32-fft); 64 ms about half of that.
#ifndef TINYSIP_ECHO_TAIL_MS
#define TINYSIP_ECHO_TAIL_MS 128
#endif

// G.722 while the echo cancellation is on: 0 offers and takes only G.711 then. On an ESP32-S3 a G.722
// call with the canceller needs 98 % of a core and skips 30 % of the microphone's audio; a G.711 call
// with it needs 46 %. The desktop is fast enough for both.
#ifndef TINYSIP_G722_WITH_ECHO_CANCELLATION
#if defined(IS_DESKTOP)
#define TINYSIP_G722_WITH_ECHO_CANCELLATION 1
#else
#define TINYSIP_G722_WITH_ECHO_CANCELLATION 0
#endif
#endif

// The latest echo the canceller finds, in ms. The echo comes after the audio waited in the speaker's and
// the microphone's buffers: about 140 ms at 8 kHz and 90 ms at 16 kHz on the Hosyond ESP32-S3 board
// with the I2S buffers below (tests/device/EchoMeasure measures it). The canceller measures the delay
// during the call and needs 2 bytes a sample for it (about 20 KB at 16 kHz).
#ifndef TINYSIP_ECHO_MAX_DELAY_MS
#define TINYSIP_ECHO_MAX_DELAY_MS 600
#endif

// The I2S buffers of arduino-audio-tools (its own defines, here with smaller defaults): I2S_BUFFER_COUNT
// DMA buffers of I2S_BUFFER_SIZE frames for each direction. During a call the speaker's buffers are full
// (the jitter buffer writes at the pace of the clock), so they are the delay of the audio: 6 x 128 frames
// are 96 ms at 8 kHz and 48 ms at 16 kHz (the arduino-audio-tools default, 6 x 512, is 384 ms at 8 kHz).
// They must outlast the longest pause of the audio (with TINYSIP_USE_AUDIO_TASK the audio task's, else
// the longest loop()), else the speaker runs dry for a moment. They apply to every I2S stream of the
// sketch, and only when TinySIP.h is included before AudioTools.h.
#ifndef I2S_BUFFER_COUNT
#define I2S_BUFFER_COUNT 6
#endif
#ifndef I2S_BUFFER_SIZE
#define I2S_BUFFER_SIZE 128
#endif

// The audio of a call in its own task (the Task of arduino-audio-tools, FreeRTOS): receiving the RTP
// packets, playing them and reading the microphone do not wait for the sketch's loop() (a redraw of the
// screen takes up to 225 ms). SipMedia::loop() then does nothing. On an ESP32 only (FreeRTOS), on by
// default; elsewhere the audio runs in loop().
#if !defined(ESP32)
#undef TINYSIP_USE_AUDIO_TASK
#define TINYSIP_USE_AUDIO_TASK 0
#elif !defined(TINYSIP_USE_AUDIO_TASK)
#define TINYSIP_USE_AUDIO_TASK 1
#endif

// The audio task: its stack (bytes on an ESP32), its priority (above loop()'s 1) and its core (0: the
// sketch's loop() runs on core 1 on an ESP32; -1 lets the scheduler choose).
#ifndef TINYSIP_AUDIO_TASK_STACK
#define TINYSIP_AUDIO_TASK_STACK 8192
#endif
#ifndef TINYSIP_AUDIO_TASK_PRIORITY
#define TINYSIP_AUDIO_TASK_PRIORITY 3
#endif
#ifndef TINYSIP_AUDIO_TASK_CORE
#define TINYSIP_AUDIO_TASK_CORE 0
#endif
