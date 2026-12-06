# Potential improvements

A list of what is missing, weak or open in TinySIP, grouped by area. Each item says where it
sits in the code, so it can be picked up without a search. Items marked **open** are known and
not started; **in progress** items are being worked on. Nothing here is a promise.

## Protocol

- **MESSAGE (RFC 3428).** Instant messages are not implemented. Routing would work like calls:
  a name goes through the server, `user@address` goes straight to the phone (see
  [Scope and limits](scope-and-limits.md)). **Open.**
- **Caller ID for outside calls.** The number shown to the outside is not the user's own number.
  **Open.**
- **Attended transfer (Replaces, RFC 3891).** Only blind transfer (REFER) exists. **Open.**
- **Transport.** UDP only. TCP and TLS would be needed for providers that require them, and for
  any use outside a trusted network. **Open.**
- **Media.** No RTCP, no jitter buffer, no RFC 2833 / RFC 4733 DTMF (the auto reply decodes
  in-band tones only). No re-INVITE and no session timers. **Open.**
- **Presence** is open / closed only (PIDF basic status). **Open.**
- **Transactions** are simplified (fixed T1 retransmission, one call at a time). The server answers
  a retransmitted request with the answer it gave (REGISTER, SUBSCRIBE, and the forwarded requests),
  but does not retransmit a forwarded request towards the callee itself: that is left to the
  caller's retransmissions. **Open.**

## Calls without a server (direct calls)

- **Phone names are not unique on the network.** Two phones with the same name would both answer
  for it. **Open.**
- **No accept-only-contacts setting.** Anyone on a direct network can ring a phone. **Open.**

## Security

- **Plain-text password on self-registration.** The `X-TinySIP-Password` header carries the
  password unencrypted when an account is created. It is sent only then (after the server's 403
  with `X-TinySIP-Self-Registration: on`), not with the REGISTER of an existing account.
  Acceptable only on a trusted network. Digest authentication is not applied to the user
  directory or the presence SUBSCRIBE. **Open.**
- **The directory is open.** Any client that can reach the server can read every account name and
  number (`docs/user-directory.md`). **Open.**
- **Passwords are kept as plain text in the server's user table.** Digest authentication needs the
  password (or HA1, RFC 2617). Storing HA1 instead would keep the password itself off the device.
  **Open.**

## Storage and persistence

- **Trunk settings and the recording are not stored.** They are set again after a restart.
  **Open.** (The phone's own settings and contacts are saved by the example, see the Telephone GUI.)
- **The phone's password is stored as plain text** in `/config.json` on the board's storage
  (`docs/telephone-gui.md`). Keeping only a digest is not possible while digest authentication needs
  the password. **Open.**
- **Registrations are not stored.** Phones register again after a restart. **Open.**

## Limits that a user can hit

- **Directory size.** The whole directory must fit in one datagram of `TINYSIP_MAX_MESSAGE_SIZE`
  (1500 bytes). A directory that does not fit is not sent, and the server logs an error. Fix
  options: a larger buffer (costs RAM on the receive side), shorter names, or a split document
  (needs a format change). **Open.**
- **User names are at most 63 bytes.** A longer name is refused by `addUser()`
  (`SipServer::kMaxUserName`). **Known limit.**
- **Maximum users and contacts.** `TINYSIP_MAX_USERS` 16 and 16 contacts on the phone
  (`kTelephoneMaxContacts`). Both are compile-time constants. **Open.**
- **Recordings.** Files up to 8 MB are read into memory and decoded; the GUI needs PSRAM on the
  ESP32 for large files. The 30 s limit applies to the converted audio. **Open.**

## Device resources

- **Memory on boards without PSRAM.** Several buffers are sized for the desktop (1500-byte receive
  buffer per transport, 8 MB recording limit). A profile for a small board would help. **Open.**
- **Background discovery needs a task.** On the ESP32 the discovery runs in a FreeRTOS task through
  the audio-tools `Task` API. The desktop build needs `USE_CPP_TASK` and `USE_STD_CONCURRENCY`
  (set in `CMakeLists.txt`). **In progress.**

## Telephone GUI

- **Edit mode has one menu item.** The Contacts menu has a single **Edit** item that toggles edit
  mode; `ListItem` cannot change its title, so it cannot show **Done**. **Open.**
- **Settings page does not scroll in the screenshot harness.** The trunk and recording sections of
  the server GUI are not visible in the picture. **Open.**
- **Ringtones are generated tones.** Three patterns (Classic, Double, Beeps) are built in; a
  ringtone from a file (as the server's recording) is not supported. **Open.**

## Server GUI

- **Recording line not in the picture.** See the Telephone GUI item above; the Auto reply section
  of the server GUI needs a scroll hook for its screenshot. **Open.**
- **Many users.** The Users page lists every account in one scrolling list. Large numbers have
  been tested only on the desktop (`USERS=n` in the screenshot harness). **Open.**
- **Web GUI for the server.** The server status screen is only on the device's display. A web page
  served by the server would show the same status and settings in a browser. **Open.**

## Testing

- **Device tests are run by hand.** `tests/call_scenarios.py` runs calls between desktop phones
  and an ESP32-S3 with `TelephoneSerialTest` (see [Call tests on the network and on the device](device-tests.md)),
  but it needs the board on a serial port: it is not part of `ctest` or of a CI run. **Open.**
- **Fuzzing is mutation-based and short in ctest.** `tests/test_fuzz.cpp` mutates valid samples for
  the SIP, URI, digest, SDP, directory, RTP and mDNS readers, and feeds a server, a client and
  TinyMDNS. `tinysip_tests` runs a few hundred inputs per target; long runs use `tinysip_fuzz`
  (AddressSanitizer, UBSan). There is no coverage-guided fuzzer (libFuzzer) and no corpus that grows.
  **Open.**
- **Discovery tests use multicast on loopback.** A sandboxed CI machine may not provide it.
  **Open.**

## Documentation

- **Screenshots of the server GUI are taken with fixed inputs** (`USERS=3`). Real sessions with
  calls are not shown. **Open.**
- **The API reference is in the headers only.** There is no generated reference. **Open.**
