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
- **REFER is not checked against the dialog peer.** `SipClient::onRefer` checks the Call-ID only,
  and the server routes REFER without a check. **Open.**
- **Transport.** UDP only. TCP and TLS would be needed for providers that require them, and for
  any use outside a trusted network. **Open.**
- **Media.** No RTCP, no jitter buffer, no RFC 2833 / RFC 4733 DTMF (the auto reply decodes
  in-band tones only). No re-INVITE and no session timers. **Open.**
- **Presence** is open / closed only (PIDF basic status). **Open.**
- **Transactions** are simplified (fixed T1 retransmission, one call at a time). **Open.**

## Calls without a server (direct calls)

- **No phone number without a server.** Discovery sends the number that the server's directory
  gives the phone. A phone in direct mode has none, so other phones show only its name. A number
  in the settings page would fill it in. **Open.**
- **No announcements on start.** A phone that starts is seen at the next query of the others (one
  interval later). RFC 6762 announcements at 1 s, 2 s, 4 s and so on would show it sooner. **Open.**
- **Phone names are not unique on the network.** Two phones with the same name would both answer
  for it. **Open.**
- **No accept-only-contacts setting.** Anyone on a direct network can ring a phone. **Open.**

## Security

- **Plain-text password on self-registration.** The `X-TinySIP-Password` header carries the
  password unencrypted. Acceptable only on a trusted network. Digest authentication is not
  applied to the user directory or the presence SUBSCRIBE. **Open.**
- **The directory is open.** Any client that can reach the server can read every account name and
  number (`docs/user-directory.md`). **Open.**
- **Passwords are kept as plain text in the server's user table.** Digest authentication needs the
  password (or HA1, RFC 2617). Storing HA1 instead would keep the password itself off the device.
  **Open.**

## Storage and persistence

- **Accounts are not saved by the examples.** `saveUsers()` exists, but neither example calls
  it. Accounts added at run time (addUser, self-registration) are lost on restart. **Open.**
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
- **Ringtone selection.** The phone rings with one fixed tone. A settings entry should let the
  user pick the ringtone (and its volume), stored with the configuration. **Open.**

## Server GUI

- **Recording line not in the picture.** See the Telephone GUI item above; the Auto reply section
  of the server GUI needs a scroll hook for its screenshot. **Open.**
- **Many registered users.** The Status page lists them in one scrolling list. Large numbers have
  been tested only on the desktop (`USERS=n` in the screenshot harness). **Open.**
- **Web GUI for the server.** The server status screen is only on the device's display. A web page
  served by the server would show the same status and settings in a browser. **Open.**
- **Users tab.** Rename the Status tab to **Users** and make the accounts editable there (name,
  password and extension, with the same checks as Add user). **Open.**
- **Remove the Registered and Routed tiles.** The counts are shown in the Info tab, so the tiles
  on the Status page are redundant. **Open.**

## Testing

- **No test on the device.** Everything runs on the desktop (emulator, SDL screenshots) and in the
  Docker interop image. ESP32 builds are compiled but not run. **Open.**
- **No fuzzing of the parsers.** SIP, SDP, mDNS and JSON readers are tested with fixed samples.
  **Open.**
- **Discovery tests use multicast on loopback.** A sandboxed CI machine may not provide it.
  **Open.**

## Documentation

- **Screenshots of the server GUI are taken with fixed inputs** (`USERS=3`). Real sessions with
  calls are not shown. **Open.**
- **The API reference is in the headers only.** There is no generated reference. **Open.**
