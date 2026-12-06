# TinySIP: a short SIP tutorial

Written for: developers new to SIP who want to run TinySIP's desktop example.

## What SIP is

SIP (RFC 3261) sets up, changes and ends calls. It carries no audio: the voice goes over RTP,
which SIP only negotiates. TinySIP has three roles:

- **User agent** (`SipClient`): a phone. It registers, places and answers calls.
- **Registrar** (`SipServer`): remembers where each user is reachable. A REGISTER stores a binding
  from the user name to the device's address.
- **Proxy** (`SipServer`): forwards requests to the device that registered the target user: INVITE,
  ACK, BYE, CANCEL, REFER and the in-call requests. It also answers SUBSCRIBE for presence and for
  the user directory (see below), and OPTIONS sent to the server itself.

A SIP address looks like `sip:bob@192.168.1.10`. The user part is the name, the host part is the
server domain.

## Run it on the desktop

Build the library once with CMake, then start three programs in three terminals:

```sh
cmake -S . -B build && cmake --build build
build/examples/tinysip_example_server   # registrar and proxy on 127.0.0.1:5060
build/examples/tinysip_example_bob      # bob answers calls
build/examples/tinysip_example_alice    # alice registers and calls bob
```

The server and client sketches also build for ESP32 and RP2040 boards. Build the sketches with
`arduino-cli`. The telephone GUI needs an ESP32 with a display (or the desktop build with SDL).
Alice's log shows the call states: calling, ringing, connected.

The desktop examples have their accounts built in (`alice`, `bob`, see `examples/CMakeLists.txt`).
On a board, the server starts with no accounts: create them with self-registration or in the
account list (see [JSON storage](json-storage.md)).

## The GUI sketches

Two sketches put the server and a telephone on a touch display, drawn with
[TinyMaterialDesign](https://github.com/pschatzmann/TinyMaterialDesign). The same code runs on an
ESP32 with a display and, on the desktop, in an SDL window.

| Sketch | What it is | Documentation |
| --- | --- | --- |
| `examples/SipServerGUI` | the server with a status screen: registered users, settings, info and log | [Server status GUI](server-gui.md) |
| `examples/TelephoneGUI` | a phone: keypad, text messages, contacts and settings | [Telephone GUI](telephone-gui.md), [Text messages on the telephone screen](text-messages-gui.md) |

**On the desktop.** The CMake build makes both when TinyMaterialDesign, TinyGPU and SDL2 are found
(TinyMaterialDesign and TinyGPU next to TinySIP, in the Arduino libraries folder, or given with
`TINYMATERIALDESIGN_DIR` and `TINYGPU_DIR`):

```sh
cmake -S . -B build && cmake --build build
mkdir -p run/server && cd run/server && ../../build/examples/SipServerGUI
mkdir -p run/phone && cd run/phone && ../../build/examples/TelephoneGUI
```

Start each in its own folder: the sketches write their JSON files (accounts, settings, contacts,
stored messages) in the folder they run in.

**On a board.** Each sketch includes the file of its board from `src/TinySIP/boards/` (the
Hosyond ESP32-S3 2.8" display by default): change that include for another board. Set
`WIFI_SSID` and `WIFI_PASSWORD` at the top of the sketch, then build and upload with the Arduino IDE
or `arduino-cli compile --upload`. The data is kept on the SD card.

**A first call and a first message.**

1. Start the server. Its account list is empty: turn on **Self registration** on its Settings page,
   so a phone can create its own account with its first registration.
2. Start a phone. Its configuration is empty, so it shows **Settings**: enter a user name and a
   password and press **Save**. Without a server address the phone finds the server by mDNS. Later,
   the settings are in the menu of the **Contacts** page.
3. Start a second phone (another board, or the desktop and a board) with another user name.
4. On the **Phone** tab, type the other user's name or number and press **Call**. On the
   **Messages** tab, choose **New message** in the menu, enter the name in **To**, type a text and press **Send**.
   A message for a user that is offline is kept by the server and delivered when that phone
   registers again.

Without any server the phones call and write to each other directly: they find each other by
mDNS and list each other on the **Contacts** page (see [mDNS discovery](mdns-discovery.md)).

At the top of `TelephoneGUI.ino`, `TELEPHONE_ACTIVE` and `MESSAGES_ACTIVE` choose what the phone
does: calls, text messages or both.

## How a call flows

Alice calls bob through the server. Each row is one message:

| Step | Message | Meaning |
| --- | --- | --- |
| 1 | REGISTER (alice, bob) | the user says where it can be reached and the server stores the binding (200). With `setAuthRequired(true)` the server first asks for a password (401) and accepts the retry with digest auth (200) |
| 2 | INVITE alice to bob | alice offers audio: the SDP lists the RTP address and codec (PCMU or PCMA) |
| 3 | 100 Trying | the server has the request |
| 4 | 180 Ringing | bob's phone rings |
| 5 | 200 OK | bob answers and sends his SDP |
| 6 | ACK | alice confirms the call; RTP audio starts |
| 7 | BYE | either side hangs up; the other answers 200 OK |

Cancel before the answer with CANCEL. Decline with a final error: `reject()` sends 603 Decline by
default, and a second call gets 486 Busy Here.

## Transfer a call

During a connected call, alice can send bob to another number (a **blind transfer**, RFC 3515):

| Step | Message | Meaning |
| --- | --- | --- |
| 1 | REFER (to bob, Refer-To: carol) | alice asks bob to call carol; `Refer-Sub: false` means no progress NOTIFYs |
| 2 | 202 Accepted | bob accepts |
| 3 | BYE (bob to alice) | bob leaves the call with alice; alice's call ends |
| 4 | INVITE (bob to carol) | bob calls carol, which rings and answers |

```cpp
client.transfer("carol");   // while connected
```

The telephone GUI does this when a number is typed during a call and Transfer is pressed.
The limits (no attended transfer, no progress report, a failed target leaves bob without a
call) are in [Scope and limits](scope-and-limits.md).

## Presence: who is online

A client can watch whether another user is online, without calling. This uses SUBSCRIBE and
NOTIFY (RFC 3856). A user is **online** (open) while it is registered at the server and
**offline** (closed) otherwise.

| Step | Message | Meaning |
| --- | --- | --- |
| 1 | SUBSCRIBE bob (Event: presence) | alice asks to be told about bob's presence |
| 2 | 200 OK | the server accepts the subscription, with its lifetime in `Expires` |
| 3 | NOTIFY | the server sends the current state of bob: a PIDF document with `open` or `closed` |
| 4 | 200 OK | alice confirms the NOTIFY |
| 5 | NOTIFY | sent again on every change, e.g. when bob registers or unregisters |

Alice renews the subscription before it expires. Unsubscribe with `Expires: 0`; the server then
sends a final NOTIFY with `Subscription-State: terminated`.

```cpp
client.onPresence([](const String& user, bool open) {
  Serial.println(user + (open ? " is online" : " is offline"));
});
client.subscribe("bob");
```

To find the users without knowing their names, subscribe to the user directory:
`client.subscribeDirectory()` gives the list of all accounts with their numbers and online state.
See [User directory](user-directory.md).

The telephone GUI does this for its Contacts page: each contact shows as online or offline, and
tapping a name puts it in the dial display. See [Presence](presence.md) for the limits, and
[Telephone GUI](telephone-gui.md) for the screen.

## Calls to and from outside numbers

Users on the server are reached by name: `sip:alice@server` is alice. A provider (a SIP trunk)
does not know names. It delivers calls by phone number, so the server must map a number to a
user. The provider assigns the server a number, the **trunk number**, for example `+4930111`.
Callers outside dial it, and the extra digits select the user:

| Dialed by the caller | Arrives at the server as | Routed to |
| --- | --- | --- |
| `+4930111101` | the trunk number `+4930111` plus extension `101` | the user with extension `101`, e.g. alice |
| `+4930111` (no extra digits) | the trunk number alone | the receptionist, if one is set; otherwise rejected (404) |
| `+49301110` or `+49301119999` (wrong number of digits, or an unknown extension) | the trunk number plus other digits | the receptionist |
| `101` on the server's own phones | the extension alone | the user with extension `101` |

The server needs these settings (on the Settings screen of the server, under **Trunk and extensions**):

- **Trunk server**: the provider's address, `IP:port`. Empty means no trunk.
- **Trunk number**: the number the provider assigned, e.g. `+4930111`.
- **Trunk user** and **Trunk password**: the account the server uses at the provider. The provider
  challenges each outgoing call, and the server answers with these.
- **Extension digits**: how many digits an extension has. The default is 3.
- **Receptionist**: the user who takes every other call (see below).

Each user has a **number** on the server: the extension of that length. The server assigns the
lowest free one when an account is added, and an extension given to the account replaces it (see
[User directory](user-directory.md#numbers)). The provider must deliver the extra digits in the
number it sends to the server. Some providers do, others send only the trunk number, and some
expect the caller to press keys after the call is answered (DTMF). Ask the provider which of these
it does; the server can route only the first.

The **receptionist** takes the calls that select no extension: a call to the trunk number alone
(for providers that do not support extensions), digits 0 or 1, a wrong number of digits, or an
unknown extension. An empty receptionist means such calls are rejected.

Calls in the other direction work by name or number. A user who dials `101` reaches that extension
on the server. A user who dials a number that no user has is sent to the trunk, and the provider
connects the call to the outside. Without a trunk such a call is rejected with 404.

To test without a provider, run the mock provider in `examples/MockProvider`. It challenges every
call and answers it, and with `INBOUND_NUMBER` it also sends one call to the server. Point the
server's trunk at it (`127.0.0.1:5070`). The routing rules are also covered by the loopback tests
in `tests/test_loopback.cpp`.

### Auto reply: the caller enters the extension

A call from the trunk that selects no valid extension can be answered by the server itself. It then:

1. answers the call and plays a recorded message, for example "Please enter the extension";
2. listens for key presses and decodes them from the audio (DTMF, with the Goertzel filters of
   arduino-audio-tools);
3. when the caller has entered the extension (or presses `#`), calls that user; `0` or `1` followed
   by `#` goes to the receptionist;
4. relays the audio between the caller and the user until one of them hangs up.

```cpp
// greeting: the recording as 8 kHz, 16 bit mono PCM, or nullptr with 0 samples for none.
// The example sketch passes nullptr and sets the recording from Settings ("Choose file": WAV, MP3, AAC).
server.setAutoAttendant(legA, 5080, legB, 5082, greeting, greetingSamples);
```

Both legs are UDP sockets that the sketch owns: leg A talks to the caller, leg B to the user. The
calls must come from the trunk, and the auto reply needs arduino-audio-tools. Only one auto reply
call runs at a time; a second call that needs it goes straight to the receptionist.

The trunk settings and the auto reply are not stored, so they are set again after a restart. See
[Scope and limits](scope-and-limits.md).

## Where to look

- **Logs.** Set the level once with `SipLogger::logger.setLevel(SipLogLevel::Debug)`.
  Info shows registrations and call states; Debug shows every message; Trace adds timers and
  retransmissions. Output goes to Serial by default; the server and telephone GUIs show the last
  lines on their Log page.
- **Client.** `src/tinysip/SipClient.h` holds the user agent state machine: registration, calls,
  transfer, presence and the directory.
- **Server.** `src/tinysip/SipServer.h` holds the registrar, the proxy, the trunk and the auto reply.
- **Directory.** `src/tinysip/SipDirectory.h` reads and writes the directory document.
- **Message format.** `src/tinysip/SipMessage.h` parses and builds the text messages.
- **Tests.** `tests/test_loopback.cpp` runs a server and several clients on the loopback interface.
  `tests/interop/run_interop.sh` runs the basic flows against Kamailio and sipsak in Docker.
