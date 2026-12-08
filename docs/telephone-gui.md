# Telephone GUI (TinyMaterialDesign)

`TelephoneGUI.h` (in `src/tinysip/guiclient/`) draws a phone on a
[TinyMaterialDesign](https://github.com/pschatzmann/TinyMaterialDesign) screen for a `SipClient`:

- a status bar at the top: the SIP user name on the left, the Wi-Fi state on the right;
- the status line (registration, calling, ringing, in-call timer) and the number being dialed;
- a 3x4 keypad and DEL / Call / End (Call becomes Answer and End becomes Reject while a call is
  incoming; Call becomes Transfer during a call, see below).

![The phone page](images/telephone.png)

*The phone page from the desktop build, before registration. The user name is at the left of the
status bar, the Wi-Fi state at the right. No SIP server runs for this picture.*

It is not part of `TinySIP.h`, so the library works without TinyMaterialDesign.

```cpp
#include <TinyMaterialDesign.h>
#include <TinySIP.h>
#include <TinySIP/gui/GUI.h>

App<RGB565> app(board, guiTheme<RGB565>());  // board: the include of boards/ (the dark theme with the TinyFonts fonts)
                                             // (see examples/TelephoneGUI)
// the logic: SIP client, discovery, files and the audio of the board (boards/)
Telephone telephone(board.microphone(), board.speaker(), SIP_SERVER);
TelephoneGUI<RGB565> phone(telephone);  // the screen, which uses the logic
SipSDMMCStorage storage;                // the files (TinySIP/storage/SipSDMMCStorage.h)

void setup() {
  app.begin();
  board.configure(storage);  // the pins of the board's SD card
  telephone.setStorage(storage);
  phone.begin(app.screen(), Bounds(0, 0, app.width(), app.height()));
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}
void loop() {
  telephone.loop();
  phone.setWifiConnected(WiFi.status() == WL_CONNECTED);
  phone.update(millis());
  app.update();
}
```

`Telephone` is the phone; the screen is only its view. `phone.begin()` begins the telephone when the
sketch has not (it reads the settings, the contacts and the messages of the last run); the client
starts once the Wi-Fi is connected and the settings are complete. `telephone.loop()` runs the phone,
`phone.update()` only the screen.

### The phone without a screen

`Telephone` (`src/TinySIP/client/Telephone.h`) is the whole phone: the SIP client, the settings, the
contacts (and their files), the start of the client (waiting for the server's mDNS announcement, the
direct fallback), the call and registration callbacks, presence, the text messages and their history,
the ringtone and the audio. It needs no display, so the phone can run in the background and a screen
can come and go: `TelephoneGUI` is only its view (a `TelephoneListener`).

```cpp
Telephone telephone(board.microphone(), board.speaker());
TelephoneGUI<RGB565>* gui = nullptr;   // created only while the phone is shown

void setup() {
  telephone.setMessagesActive(true);
  telephone.onCallStateChanged = [](SipCallState state, const String& peer) {
    if (state == SipCallState::Incoming) { /* switch the screen on, show the phone */ }
  };
  telephone.begin();  // the settings, the contacts and the messages of the last run
}
void loop() {
  telephone.setWifiConnected(WiFi.status() == WL_CONNECTED);
  telephone.loop();
  if (gui) gui->update(millis());
}
void showPhone() {
  gui = new TelephoneGUI<RGB565>(telephone);  // attaches to the running telephone
  gui->begin(screen, bounds);
}
void hidePhone() { delete gui; gui = nullptr; }  // the telephone goes on
```

- Without a view a text message that comes in goes to the history and counts as unread
  (`unreadCount()`); the next view shows the unread marks.
- `onAudioActive(bool)`: the ringtone or a call starts or ends, so a host can stop other sounds.
- `TelephoneGUI::setStatusBarVisible(false)` leaves out the status bar, when the host shows the time
  and the Wi-Fi itself.

`Telephone` has a few hooks for hosts that own the audio and the files:
`setAudioStarted(true)` (the host has begun the codec in `RXTX_MODE`; the telephone does not begin it
again), `isRinging()` and `setStorageFolder("/.tinyos/phone")` (the folder of the settings, contacts
and messages). The [TinyOS](https://github.com/pschatzmann/TinyOS) Phone app uses them.

### Structure of the screen

The screen follows the TimeServices app: one class per page or dialog, each with its own widgets
and layout. `TelephoneGUI` is the coordinator of the screen: it owns the status bar and the tabs, forwards the
actions to the `Telephone` and keeps the public API (the sketch and the tests use it).

| Class (header in `src/tinysip/`) | Shows |
| --- | --- |
| `PhonePage.h` | the keypad, the dial display and the Call, End and DEL actions |
| `ContactsPage.h` | the list of the addresses, the menu button and the rows' Edit icons |
| `ContactMenu.h` | the menu of the Contacts page: Add, Edit, Discover and Settings |
| `PageMenu.h` | the menu icon in the title row of Phone, Messages and Log, and its menu (Settings; Messages also New message) |
| `ContactEditDialog.h` | the Add and Edit panel: the fields, Delete and OK |
| `DeleteContactDialog.h` | the delete confirmation |
| `NumberChooserDialog.h` | the numbers of an address: a tap calls one of them |
| `MessagesPage.h` | the conversations and one conversation as bubbles (text messages) |
| `SettingsPage.h` | the user, the password and the server |
| `LogPage.h` | the last lines of the SIP log |
| `IncomingCallDialog.h` | Reject and Answer over any page |

The pages and dialogs share `TelephoneContext.h` (the state of the phone and the actions that touch
more than one page, such as showing a page or dialing a number). `TelephoneWidgets.h` holds the
parts they have in common (the presence icon, the source icons and the sizes).

## Tabs and settings

Tabs at the bottom of the screen select the page: **Phone**, **Messages**, **Contacts** and **Log**.
**Settings** is not a tab: each page has a menu icon at the right of its title row, and each menu has
**Settings** (Phone and Log: only Settings; Messages: New message and Settings; Contacts: Add, Edit,
Discover and Settings). The phone also shows it by itself while the
configuration is not complete. While it is open no tab is selected; Cancel goes back to the
page it was opened from. Calls and text messages can be turned off separately before `begin()`:

```cpp
gui.setTelephoneActive(true);   // false: no Phone tab, incoming calls are refused
gui.setMessagesActive(true);    // false: no Messages tab, incoming messages get 405
gui.begin(...);
```

With both false the telephone is turned on. Without the Phone tab, a tap on a contact opens a
conversation with it instead of dialing.

- **Settings** (the menu of any page) holds the fields, edited with the on-screen keyboard:
  - **User** and **Password**: the account the phone registers with;
  - **Number**: the phone number the other phones show in direct mode (digits only; with a server,
    the server's number is used);
  - **Server**: an IP address. Empty means the server is found by mDNS (see
    [mDNS discovery](mdns-discovery.md));
  - **Ring** and **Volume**: the tone of an incoming call (Classic, Double, Beeps) and its volume
    (Silent, 25 % to 100 %). Each tap chooses the next one and plays it for 3 s. Saving only a new
    ringtone does not restart the SIP client;
  - **Calls**: *all*, or *contacts*. With *contacts* a call rings only when the caller
    is a contact added by hand (by its name or one of its numbers) or a user of the server's
    directory; any other caller gets 403 and the phone stays silent. A phone that is only found on
    the network does not count. The caller's name is what its INVITE says: this keeps strangers from
    ringing the phone, it does not authenticate them. Changing it does not restart the SIP client;
  - **Echo cancel**: *on* removes the far end's voice that the speaker sends back into the
    microphone (for a board whose speaker is close to its microphone), with the canceller the sketch set
    (`telephone.setEchoCanceller()`, as the TelephoneGUI example does; see [Echo cancellation](echo-cancellation.md)).
    It applies from the next call on. Off by default.
  Switching tabs keeps what was typed on the settings page.

![Settings on the first start](images/telephone-config.png)

*Settings on the first start: the configuration is empty and the phone shows this page.*

![Settings with the password hidden](images/telephone-password.png)

*The password is shown as dots. **Show** reveals it.*

- **Log** shows the last 12 lines of the SIP log, cut at 36 characters. The log is still written
  to Serial.

![The Log page](images/telephone-log.png)

*The Log page: the last SIP lines, cut at 36 characters.*

The configuration starts empty. While the user or the password is empty, the settings page is shown
at start-up and the phone cannot register. Save applies the configuration and starts the client;
Cancel is only enabled once a complete configuration exists. `phone.applyConfig(cfg)` does the same
from code.

The settings are saved as JSON,
`{"user":"alice","password":"...","server":"192.168.1.10","number":"","ringtone":0,"ringVolume":50,"contactsOnly":false,"echoCancel":false}`, each
time they are applied (the screen saves them through `phone.saveConfig(print)`). At the next start
`phone.loadConfig(text, length)` shows them again, and the client starts at once when the user and
the password are present (`phone.loadConfig` itself does not start the client). The example keeps the
file `/config.json` in the storage it assigns with `telephone.setStorage()`: the board's SD card
(`SipSDMMCStorage`), or the SD_MMC directory of the emulator on the desktop (the working directory unless
`SD_MMC_ROOT` is set). An SD card on SPI, a Windows share or a FTP server work too (see
[Storage of the files](storage.md)); without a storage nothing is saved. The text messages are kept next
to it in `/messages.json` (see [Text messages on the telephone screen](text-messages-gui.md#limits)).
**The password is stored as plain text** in that file, so anyone with access to the board's storage
can read it. Passwords longer than 63 bytes are not loaded (`TINYSIP_JSON_TEXT_MAX`).

![Settings with the configuration applied](images/telephone-settings.png)

*Settings after the configuration was applied: the fields show the configuration in use (here
`alice`), and the status bar shows the same user name.*

## Contacts

The Contacts page lists the users of the server, with a status icon: a filled dot when the user is
online (registered now), a ring when it is offline. The phone subscribes to the
[user directory](user-directory.md) after it registers, so the list and its status are kept up to
date by the server, and new users appear by themselves. The phone's own user is left out. Each
listed user also gets a presence subscription (see [Presence](presence.md)).

Tap a user to put its name in the dial display, then press Call.

![The Contacts page](images/telephone-contacts.png)

*The Contacts page. No server with users is running for this picture, so the list is empty.*

### Contacts kept in the phone

A server without a user directory answers the phone's directory SUBSCRIBE with 489 (Bad Event) or
501 (Not Implemented). The phone then makes its contacts editable by itself
(`onDirectoryUnsupported` calls `setContactsEditable(true)`), and the application can do the same:

```cpp
phone.setContactsEditable(true);   // the phone keeps its own contacts
phone.addContact("bob");           // an address, the same as the Add dialog takes
bool editable = phone.isContactEditable();
```

While the contacts are editable:

- The Contacts page shows the phone's own list. A menu button at its top right opens **Add**,
  **Edit**, **Discover** and **Settings**, in every mode. Add, Edit and Delete work on the manual addresses in every
  mode, so the ones loaded from the file can be added, changed and removed.
- **Discover** deletes the addresses that come from the server and from discovery (the manual ones
  stay), then asks the server for its users again and the phones on the network for their names.
  The list fills in again within a few seconds.
- **Add** opens the address field with the keyboard. **OK** adds the address. If the address is
  empty, not a valid user name, your own, already listed, or the list is full (16), the reason is
  shown in the field and the dialog stays open.
- **Edit** shows an Edit (pencil) icon next to each address. It opens the Edit dialog with every field of
  the contact: the name (typed for a manual address), the server number as display-only text (or "not
  assigned"), with the address found on the network and the sources, and three number fields, **Home**, **Work** and **Mobile**. Each number is typed as
  it is written (spaces and brackets are kept); the dialed form drops the spaces, brackets and hyphens of a
  telephone number. A contact keeps at most three numbers; a number with another label (from an older
  file) is kept with them, and saving then asks to clear one when the total is over three. **Delete** in the dialog (manual addresses only) asks for confirmation first. Choose
  **Done** (the Edit item while the icons are shown) to hide them. In edit mode, tapping an address does not dial it.
- A tap on a contact with one number dials it. A contact with several numbers opens a selection dialog that
  lists them (**Call bob**): the tap on a number dials that one, **Cancel** closes the dialog. A number that
  is a user name or `user@address:port` is dialed as typed.
- The addresses added by hand are saved as JSON, `{"contacts":[{"name":"bob","numbers":[{"label":"mobile",
  "number":"bob-mobile"}]}]}` (`numbers` only when the name is not dialed), after
  Add, Edit or Delete, through `phone.saveContacts(print)`. At the
  next start `phone.loadContacts(text, length)` adds them again. The example keeps the file
  `/contacts.json` in the storage, next to `/config.json`.
  The server's users and the phones found on the network are listed with them, as described in
  [One address list](#one-address-list). Their name and extension (or address) come from the server, so
  they are not edited. Their **Edit** icon opens the dialog for the numbers: a number added there is kept with the
  row, and clearing all of them takes the row back to the server's. A manual address has its name edited
  as well; **Delete** removes its manual part from the list.
- The phone's own entry is the user name from the settings. It is listed as soon as the settings are
  applied (source **Own**), and it gets its number when the server's directory knows the account. It is
  read-only and cannot be added by hand. A tap on it does not call it: with one alternative number (added
  by hand) that number is dialed, with several the list of them opens, and with none nothing happens. The
  directory only lists accounts the server has: the account
  must exist on the server (added there, or created by self-registration), otherwise the registration
  is refused and no directory arrives.
- A number that is not a user, such as `+4930111999`, can be defined as a manual number of a contact
  (it is typed in one of the number fields of the Edit dialog, where `+` is available). The server sends a call to
  such a number to its trunk, when a trunk is set. The dial pad types digits, `*` and `#` only, so an
  external number is dialed from its contact.

![The contacts, editable](images/telephone-contacts-list.png)

*The contacts kept in the phone: `bob` and `carol`, with their presence icons.*

![Edit mode](images/telephone-contacts-edit.png)

*Edit mode: each address has an Edit icon. The menu button is at the top right.*

![The Contacts menu](images/telephone-contacts-menu.png)

*The menu: Add, Edit, Discover and Settings.*

![The Add dialog](images/telephone-contacts-add.png)

*The Add dialog: type the address, then OK. The same dialog renames a contact.*

![The delete confirmation](images/telephone-contacts-delete.png)

![The Edit dialog with every field of the contact](images/telephone-contacts-rename.png)

*The Edit dialog of `bob`: the name, the server number (display only), and the Home, Work and Mobile numbers.
The Delete button is shown because the address was added by hand. On a small screen the form moves up when a
lower field is typed in, so the field stays above the keyboard.*

![Choosing the number to call](images/telephone-contacts-choose.png)

*A tap on `bob` lists the numbers to pick from; a contact with one number is dialed at once.*

*Delete asks first. Here `carol` is about to be removed.*

### One address list

The Contacts page shows one list of addresses. Each address is one row, and each source adds its rows to
the same list:

- the **server's users** (from the [user directory](user-directory.md)): name, number, presence;
- the **phone's own contacts** (names, editable as above);
- the **phones found on the network** by discovery: name, number, address and SIP port.

A name in several sources is one row. The number comes from the server first, then from discovery.
Each row keeps a bitmask of its sources (`PhoneContact::sources`: `kSourceServer`,
`kSourceDiscovery`, `kSourceManual`), so a row can come from more than one at once. A source changes only its
own bits: when the server or discovery stops seeing an address, only its bit goes, and the row stays
if the phone added it by hand. The Edit dialog
shows them under the address, e.g. `Sources: Server, Discovery, Manual`.
A contact with one number is dialed at once; with several, the list picks one (see [Contacts kept in the phone](#contacts-kept-in-the-phone)). A
phone found on the network is dialed at `name@ip:port`, so it is called without the server; a server
user is dialed by its name, and the server routes the call.

### Direct mode: no server

When no server answers (no mDNS answer and no `SIP_SERVER` in the sketch), the example starts the
phone in direct mode. The status line then reads **No server: direct calls** (or **Name used by
&lt;address&gt;** when another phone on the network has the same name, see
[mDNS discovery](mdns-discovery.md#phones-on-the-network)), the contacts are the
phone's own list (Add and Edit, as above), and the phones found on the network are listed after
them with a filled dot. Tap one to put its `name@address:port` in the dial display and press Call.
Discovery runs in the background in both modes (see [mDNS discovery](mdns-discovery.md#phones-on-the-network));
the phones are asked once per discovery interval (2 s by default; the example sets it with
`DISCOVERY_INTERVAL_MS`), and **Discover** asks at once.

Calling by name needs a server; in direct mode a plain name is refused.

## Messages

The **Messages** tab reads and writes text messages, as conversations with bubbles. See
[Text messages on the telephone screen](text-messages-gui.md).

![The list of conversations](images/telephone-messages.png)

## Incoming calls

An incoming call opens a popup on any page, with the caller's name and **Answer** and **Reject**.
Answer connects the call; Reject declines it. If the caller hangs up first, the popup closes. The
phone page also shows the call as before (**Answer** and **Reject** on its buttons).

![The incoming-call popup](images/telephone-incoming.png)

*The popup over the Phone page, for a call from `bob`.*

While the call is incoming the phone rings with the ringtone of the settings:

| Ringtone | Tone | Pattern |
|---|---|---|
| Classic (default) | 440 Hz + 480 Hz | 2 s on, 4 s off |
| Double | 400 Hz + 450 Hz | 0.4 s on, 0.2 s off, 0.4 s on, 2 s off |
| Beeps | 880 Hz | three 0.15 s beeps, then 1.35 s off |

The caller always hears the Classic pattern as ringback while its call is ringing. `Telephone`
makes the tone (`setRingtone(index, volume)`, `previewRingtone(ms)`) and writes it to the `AudioStream` the sketch
gives it (`Telephone telephone(microphone, speaker)`), as 16 bit mono 8 kHz PCM. The microphone is
the input of the calls: it is sent to the peer over RTP, and the peer's voice is written to the speaker. The screen only reports the
call state (`telephone.ringing(...)`). Without an output the phone is silent.

Each board has a class in its file under `src/TinySIP/boards/` (see [Boards](#boards)) that owns its
audio: `board.speaker()` and `board.microphone()`. The codec of the Hosyond and the Guition P4 boards
(`AudioBoardStream`, one stream for both), the I2S output of the Guition S3 4.3" board (no microphone:
`microphone()` is silent), the internal DAC and ADC of the CYD 2.4" board (`AnalogAudioStream`), and on
the desktop `MiniAudioStream` (`tinysip_desktop_audio`). The output is set to the ringtone's format (8 kHz,
mono, 16 bit) and then begun. The screenshot targets for the incoming call and the screen
test link the desktop target. Without a sound device the phone prints "No audio output" and
stays silent.

## Transfer during a call

While a call is connected, type the number on the keypad and press **Transfer** (the Call button
changes its label). The keypad is usable during the call for this. The call is sent to that number
by blind transfer (`SipClient::transfer()`, RFC 3515 without progress NOTIFYs): the other party
leaves this call and calls the number, and this call ends. The target can also be a user name, e.g.
`bob`, as with Call. If the other party cannot reach the target, its call fails and it is left
without a call. See [Scope and limits](scope-and-limits.md#transfer).

## Examples and screenshots

The example `examples/TelephoneGUI` runs on the ESP32 touch display and, with
`TINYMATERIALDESIGN_DIR` and `TINYGPU_DIR` set at configure time, in an SDL window on the desktop.
The same code runs on both. The board comes from the include in `src/TinySIP/boards/` (one file per
board, with its display and audio), so the boards without one, such as the RP2040, do not build.

### Boards

Each file in `src/TinySIP/boards/` defines a class for its board and the object `board`. The class is
the display of TinyGPU (the sketch passes `board` to the App) and a `SipBoard`
(`boards/SipBoard.h`):

- `speaker()` and `microphone()`: the audio of the board. They are the same stream on a codec with
  both. `hasMicrophone()` is false when `microphone()` only gives silence.
- `configure(SipSDMMCStorage&)` and `configure(SipSDStorage&)`: set the pins of the board's SD card on
  the storage, which applies them in its `begin()`, before it mounts the card. They return false when
  the board has no such card. `configure()` of a storage on the network (SMB, FTP) does nothing.

| File | Class | Audio | SD_MMC | SD on SPI (SCK, MISO, MOSI, CS) |
|---|---|---|---|---|
| `Desktop.h` | `DesktopBoard` | MiniAudio, both | a directory | the paths of the computer |
| `HosyondESP32S3_28.h` | `HosyondBoard` | ES8311, both | CLK 38, CMD 40, D0 39, D1 41, D2 48, D3 47 | 38, 39, 40, 47 |
| `GuitionESP32P4_43.h` | `GuitionESP32P4Board` | ES8311, both | CLK 43, CMD 44, D0..D3 39..42 | 43, 39, 44, 42 |
| `GuitionESP32S3_43.h` | `GuitionESP32S3Board` | I2S speaker, no microphone | no | 12, 13, 11, 10 |
| `ESP32CYD24.h` | `ESP32CYD24Board` | DAC and ADC | no | 18, 19, 23, 5 |

The Hosyond pins are those of arduino-audio-driver (`ESP32S3HosyondDisplay.h`). The Guition P4 pins are
those of TinyGPU, and they are the same as the ESP32-P4 board of Waveshare in arduino-audio-driver.
The SD pins of the Guition S3 and the CYD come from the vendors' documentation and have not been checked
on a board. On SPI, the card gets a bus of its own (HSPI), so the display keeps the default bus.

The pictures in the sections above come from the desktop screenshot targets, which render the
phone to a BMP file:

| Target | Page | Picture in this document |
| --- | --- | --- |
| `tinysip_telephone_screenshot` | the phone, after applying a test account (`USER` and `PASSWORD` in `tests/CMakeLists.txt`) | `images/telephone.png` |
| `tinysip_telephone_config_screenshot` | the settings page as it is on the first start | `images/telephone-config.png` |
| `tinysip_telephone_password_screenshot` | the settings page with the password hidden | `images/telephone-password.png` |
| `tinysip_telephone_settings_screenshot` | the settings page with the configuration applied | `images/telephone-settings.png` |
| `tinysip_telephone_contacts_screenshot` | the contacts page | `images/telephone-contacts.png` |
| `tinysip_telephone_log_screenshot` | the log page | `images/telephone-log.png` |
| `tinysip_telephone_contacts_list_screenshot` | the contacts kept in the phone | `images/telephone-contacts-list.png` |
| `tinysip_telephone_contacts_edit_screenshot` | edit mode of the contacts | `images/telephone-contacts-edit.png` |
| `tinysip_telephone_contacts_menu_screenshot` | the Contacts menu | `images/telephone-contacts-menu.png` |
| `tinysip_telephone_contacts_add_screenshot` | the Add dialog | `images/telephone-contacts-add.png` |
| `tinysip_telephone_contacts_delete_screenshot` | the delete confirmation | `images/telephone-contacts-delete.png` |
| `tinysip_telephone_contacts_rename_screenshot` | the Edit dialog with the sources | `images/telephone-contacts-rename.png` |
| `tinysip_telephone_incoming_screenshot` | the incoming-call popup | `images/telephone-incoming.png` |
| `tinysip_telephone_choose_screenshot` | the selection dialog for a contact with several numbers | `images/telephone-contacts-choose.png` |
| `tinysip_telephone_screen_test` with `TEL_HOOK=messages` | the list of conversations | `images/telephone-messages.png` |
| `tinysip_telephone_screen_test` with `TEL_HOOK=conversation` | one conversation | `images/telephone-conversation.png` |

The targets write BMP files to the build folder (`tests/telephone*.bmp`). The pictures above are
PNG copies of them, kept in `docs/images/`.
