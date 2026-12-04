# Configuration

Every limit is a `#define` that can be overridden before including `TinySIP.h`.
All of them are in one place, `src/tinysip/SipConfig.h`, which is the file to edit to change a default.
The ones of the telephone are `TINYSIP_TELEPHONE_LOCAL_PORT` (default 5062) and
`TINYSIP_DISCOVERY_INTERVAL_MS` (default 2000, how often the phones are asked). Audio: define
`TINYSIP_NO_AUDIOTOOLS` to leave arduino-audio-tools out even when it is installed. The
`TINYSIP_HAS_*` macros are set by the library from what it finds; they are not settings.

For example `TINYSIP_MAX_BINDINGS`, `TINYSIP_MAX_USERS`,
`TINYSIP_MAX_TRANSACTIONS`, `TINYSIP_T1_MS`, `TINYSIP_LOG_LEVEL` (0–5, output on Serial),
and `TINYSIP_JSON_TEXT_MAX` (longest user name or password read from JSON, see
[JSON storage](json-storage.md)). Presence: `TINYSIP_MAX_SUBSCRIPTIONS` (server) and
`TINYSIP_MAX_BUDDIES` (client), see [Presence](presence.md). Trunk and auto reply: `TINYSIP_MAX_TRUNK_CALLS`
(calls waiting for the trunk's digest answer, default 4), `TINYSIP_IVR_TIMEOUT_MS` (milliseconds without a key press
before the call goes to the receptionist, default 10000) and `TINYSIP_IVR_CONNECT_MS` (milliseconds for the callee to
answer, default 30000), see [Tutorial](tutorial.md).

Set at run time, not with `#define`: the extension length (`setExtensionLength()`, default 3, the number
of digits of the numbers the server assigns, 1 to 9, see [User directory](user-directory.md)), the trunk and the
receptionist (`setTrunk()`, `setReceptionist()`), and the auto reply (`setAutoAttendant()`).
