# Potential improvements

A list of what is missing, weak or open in TinySIP, grouped by area. Each item says where it
sits in the code, so it can be picked up without a search. Items marked **open** are known and
not started; **in progress** items are being worked on. Nothing here is a promise.

## Protocol

- **Caller ID for outside calls.** The number shown to the outside is not the user's own number.
  **Open.**
- **Attended transfer (Replaces, RFC 3891).** Only blind transfer (REFER) exists. **Open.**
- **Transport.** UDP only. TCP and TLS would be needed for providers that require them, and for
  any use outside a trusted network. **Open.**
- **Media.** No RTCP, no RFC 2833 / RFC 4733 DTMF (the auto reply decodes in-band tones only). No
  re-INVITE and no session timers. The jitter buffer has a fixed prefill (40 ms) and conceals a lost
  packet by repeating the one before it; it does not adapt its delay to the network. **Open.**
- **More codecs.** G.711 (PCMU, PCMA) and, with `TINYSIP_USE_G722`, G.722 (wideband, 16 kHz) are
  offered. Opus, GSM or iLBC would need their encoders and decoders. The server forwards the SDP of a
  call unchanged, but its auto reply takes G.711 only. **Open.**
- **Echo cancellation removes about 17 dB of the board's real echo, and is slow.** The MDF canceller
  of arduino-audio-tools finds the delay of the echo (136 ms at 8 kHz on the Hosyond board; `tests/device/EchoMeasure` measures it) and removes
  about 40 dB of a simulated echo, but only about 17 dB of the real one: the rest needs a residual echo
  suppressor (as speexdsp's preprocessor), which is missing. With the FFT of esp32-fft and the FFT
  code compiled with -O2 it takes 19 % of a core in a G.711 call and 43 % in a G.722 call on an
  ESP32-S3 (before: 28 % and 64 % with FFTReal at -Os; see
  [Echo cancellation](echo-cancellation.md#the-fft-of-the-mdf-canceller)). The sketch sets the canceller
  up (there is no default); it is off until turned on (the **Echo cancel** setting). **Open** (the
  residual echo).
- **The board's audio adds about 100 ms of delay.** The I2S buffers are 6 x 128 frames
  (`I2S_BUFFER_COUNT`, `I2S_BUFFER_SIZE` in `SipConfig.h`; the defaults of arduino-audio-tools, 6 x 512,
  gave 426 ms of echo delay at 8 kHz). A click played on the Hosyond board's speaker comes back after
  136 ms (8 kHz) and 86 ms (16 kHz). On an ESP32 the audio runs in its own task, so the screen's redraws
  (up to 225 ms) do not let these small buffers run dry; elsewhere the audio still runs in `loop()`.
  **Done on the ESP32.**
- **G.722 with echo cancellation is too slow on an ESP32-S3.** The audio task of a G.722 call takes
  45 % of a core, the canceller (MDF with esp32-fft) another 43 %: the task is busy 98 % of the time,
  falls behind and skips 30 % of the microphone's audio (with FFTReal at -Os it was 64 % and 40 %).
  G.711 with echo cancellation works (46 %). Possible fixes:
  - offer and take only G.711 while echo cancellation is on (`SipClient`: where it offers G.722 in the
    INVITE and takes it from an offer or an answer);
  - a faster canceller: esp32-fft is already the fastest FFT driver (esp-dsp, `AudioEspressifFFT`, is
    slower; see [Echo cancellation](echo-cancellation.md#the-drivers-compared)); `TINYSIP_ECHO_TAIL_MS`
    64 halves MDF's time; speexdsp's fixed-point build;
  - the LMS filter (`SipLMSEchoCanceller`, with a 16 ms filter) removes as much but takes 52 % at
    16 kHz, more than MDF now;
  - the canceller in a task of its own on the other core (it would share it with the screen).
  Until then: turn G.722 off (`setG722(false)`) when echo cancellation is on. **Open.**
- **Packets lost on the board's WiFi.** In the device tests the ESP32-S3 sometimes cannot send
  (`endPacket(): could not send data: 12`, no buffer): RTP packets and even an INVITE are lost. 40 ms
  packets would halve the packet rate. **Open.**
- **Presence** is open / closed only (PIDF basic status). **Open.**
- **Transactions** are simplified (fixed T1 retransmission, one call at a time). A forwarded INVITE
  that rings longer than Timer C (`TINYSIP_INVITE_TIMEOUT_MS`) is dropped without a CANCEL to the
  callee. **Open.**

## Security

- **Plain-text password on self-registration.** The `X-TinySIP-Password` header carries the
  password unencrypted when an account is created. It is sent only then (after the server's 403
  with `X-TinySIP-Self-Registration: on`), not with the REGISTER of an existing account.
  Acceptable only on a trusted network. Digest authentication is not applied to the user
  directory or the presence SUBSCRIBE. **Open.**
- **The directory is open.** Any client that can reach the server can read every account name and
  number (`docs/user-directory.md`). **Open.**

## Storage and persistence

- **Trunk settings and the recording are not stored.** They are set again after a restart.
  **Open.** (The phone's own settings and contacts are saved by the example, see the Telephone GUI.)
- **The phone's password is stored as plain text** in `/config.json` on the board's storage
  (`docs/telephone-gui.md`). Keeping only a digest is not possible while digest authentication needs
  the password. **Open.**
- **Registrations are not stored.** Phones register again after a restart. **Open.**
- **Unread counts and times of the phone's messages are not stored.** The messages are kept in
  `/messages.json`, but after a restart no conversation is marked unread and the times are empty.
  **Open.**
- **Stored messages never expire.** The server keeps the messages for offline users until they
  register or the account is deleted. An age limit needs a clock (NTP) for the time a message came.
  **Open.**
- **The message file is written again for each change.** `SipFileMessageStore` copies the whole file
  to add or remove one message: simple and safe against a power cut, but it writes the SD card
  `TINYSIP_MAX_STORED_MESSAGES` times more than needed when the store is full. **Known limit.**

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

## Boards

- **The board classes belong in a library of their own.** `src/TinySIP/boards/` has one class per
  board (see [Boards](telephone-gui.md#boards)): the display of TinyGPU, the speaker and the
  microphone (`speaker()`, `microphone()`), the start of the audio with the board's settings
  (`begin()`), and the pins of the SD card (`configure()`). None of this is about SIP, and TinyOS
  repeats the same per-board display, audio and storage setup in its `Device.h`. A split in two:
  - The pins go to arduino-audio-driver, which already describes boards by their pins (I2C, I2S,
    amplifier, SD on SPI) and has the SD pins of the Hosyond board. The Guition S3, Guition P4 and
    CYD boards would be added there, so that a pin is defined in one place.
  - The board classes go to a new small library (e.g. "TinyBoards") that depends on TinyGPU,
    arduino-audio-tools and arduino-audio-driver. TinyGPU itself is not the place: it would pull the
    audio into projects that only use the display. TinySIP, TinyOS and the TinyMaterialDesign
    examples would use it.
  The new library would not know `SipStorage`: it gives the pins (e.g. `sdmmcPins()`,
  `sdSpiPins()`), and TinySIP keeps one line of adapter, `storage.setPins(board.sdmmcPins())`, in
  place of `board.configure(storage)`. **Open.**
- **The SD pins of the Guition S3 and the CYD boards are not checked.** They come from the vendors'
  documentation (they are not in arduino-audio-driver or TinyGPU), and no card has been read on these
  boards. **Open.**

## Telephone GUI

- **Ringtones are generated tones.** Three patterns (Classic, Double, Beeps) are built in; a
  ringtone from a file (as the server's recording) is not supported. **Open.**
- **No notification for a new message.** A message that comes in marks the Messages tab (**Messages\***)
  and shows a badge in the list, but plays no sound and shows no popup on the other pages. **Open.**

## Server GUI

- **Settings page does not scroll in the screenshot harness.** The trunk, recording and Auto reply
  sections of the server's Settings page are not visible in the pictures; the harness needs a scroll
  hook. **Open.**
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
