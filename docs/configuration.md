# Configuration

Every limit is a `#define` that can be overridden before including `TinySIP.h`.
All of them are in one place, `src/tinysip/SipConfig.h`, which is the file to edit to change a default.
The ones of the telephone are `TINYSIP_TELEPHONE_LOCAL_PORT` (default 5062) and
`TINYSIP_DISCOVERY_INTERVAL_MS` (default 2000, how often the phones are asked). Audio: define
`TINYSIP_USE_AUDIOTOOLS` to use arduino-audio-tools, and `TINYSIP_USE_G722` 1 to offer G.722 as well
(default 0, needs codec-g722, see [Audio](audio.md#g722-wideband)). `TINYSIP_USE_ECHO_CANCELLATION` 0 leaves the
echo canceller out (default 1 with audio-tools; it runs only when the sketch set a canceller and turned it on, see [Echo cancellation](echo-cancellation.md)).
`TINYSIP_G722_WITH_ECHO_CANCELLATION` 0 (the default on a board, 1 on the desktop) offers and takes only
G.711 while the canceller runs: G.722 with echo cancellation is too slow on an ESP32-S3.
On an ESP32 the audio of a call runs in its own task: `TINYSIP_USE_AUDIO_TASK` 0 runs it in `loop()`
instead (see [Audio](audio.md#the-audio-task)).

For example `TINYSIP_MAX_BINDINGS`, `TINYSIP_MAX_USERS`,
`TINYSIP_MAX_TRANSACTIONS`, `TINYSIP_T1_MS`, `TINYSIP_LOG_LEVEL` (0–5, output on Serial),
`TINYSIP_INVITE_TIMEOUT_MS` (how long a forwarded INVITE stays open after a 180 Ringing, default 185000),
`TINYSIP_MAX_TEXT_BYTES` (longest text of a MESSAGE, default 800) and `TINYSIP_MAX_STORED_MESSAGES`
(messages the server keeps for users that are offline, default 16), `TINYSIP_STORED_MESSAGE_MAX_AGE_S`
(a stored message older than this is dropped, default 7 days, 0 keeps them), `TINYSIP_MAX_MESSAGE_DELIVERIES`
(users whose stored messages are delivered at the same time, default 4), see [Text messages](text-messages.md),
`TINYSIP_REALM` (the digest realm of the server, default "tinysip": the saved accounts are valid for
it only), and `TINYSIP_JSON_TEXT_MAX` (longest user name, password or HA1 read from JSON, see
[JSON storage](json-storage.md)). Presence: `TINYSIP_MAX_SUBSCRIPTIONS` (server) and
`TINYSIP_MAX_BUDDIES` (client), see [Presence](presence.md). Trunk and auto reply: `TINYSIP_MAX_TRUNK_CALLS`
(calls waiting for the trunk's digest answer, default 4), `TINYSIP_IVR_TIMEOUT_MS` (milliseconds without a key press
before the call goes to the receptionist, default 10000) and `TINYSIP_IVR_CONNECT_MS` (milliseconds for the callee to
answer, default 30000), see [Tutorial](tutorial.md).

Set at run time, not with `#define`: the extension length (`setExtensionLength()`, default 3, the number
of digits of the numbers the server assigns, 1 to 9, see [User directory](user-directory.md)), the trunk and the
receptionist (`setTrunk()`, `setReceptionist()`), and the auto reply (`setAutoAttendant()`).

## The clock

The times of the text messages (the phone's list, the age of the server's stored messages) come from
`SipClock`: seconds since 1970, 0 while not known. On the ESP32 the telephone (at the first Wi-Fi
connection) and the server (in `begin()`) start NTP with `TINYSIP_NTP_SERVER` (default
`"pool.ntp.org"`, `""` turns it off). On the desktop the system clock is used. A host that sets the
clock itself calls `SipClock::setNtpServer(nullptr)` (TinyOS does: its time services set `time()`).
