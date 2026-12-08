# Server status GUI (TinyMaterialDesign)

`SipServerGUI.h` (in `src/tinysip/guiserver/`) draws a `SipServer` on a
[TinyMaterialDesign](https://github.com/pschatzmann/TinyMaterialDesign) screen. Tabs at the
bottom select the pages:

- **Status:** the registered and routed counts, and the registered users: one row each, with the
  number the server assigned, e.g. `alice (101)`, and the address. The list scrolls when there are
  many. A tap on a user opens **Edit user**: a new password, a new extension, or Delete. The password
  field starts empty, because the server keeps only the digest of the password (see
  [JSON storage](json-storage.md)); left empty, the password stays as it is.

![The Status page](images/server-status.png)

*The Status page with three registered users. The numbers are the server's, and the address is
where each one registered from.*
- **Settings:** the security switches (authentication, self registration), the log level
  (Error, Warning, Info), and the trunk and extension settings described below.
- **Info:** the domain, port, and the capacity of the server.

![The Info page](images/server-info.png)

*The Info page: domain and port, and the capacity (accounts, registrations, subscriptions).
This picture was taken without users.*

- **Log:** the last log lines.

![The Log page](images/server-log.png)

*The Log page after three users registered: each registration and expiry is one line.*

The status bar shows the address and the Wi-Fi state on every page. The menu button at the top
right opens: **Reset routed count**, **Clear log**, and **Shut down** (which stops the SIP
server after a confirmation).

![The menu](images/server-menu.png)

*The menu, opened on the Status page.*

## Trunk and extensions

![The Settings page](images/server-settings.png)

*The Settings page: the security switches, the log level, and the start of the trunk section. The
trunk and recording sections are further down the page.*

The Settings page has a section **Trunk and extensions**:

| Field | Meaning |
| --- | --- |
| Trunk server | the provider's address, `IP:port`; empty means no trunk |
| Trunk number | the number the provider assigned, e.g. `+4930111` |
| Trunk user, Trunk password | the account at the provider, for its digest challenge |
| Extension digits | digits per extension (default 3) |
| Receptionist | the user who takes the calls that select no extension |

With a storage (`gui.setStorage()`, `gui.loadStorage()`) these settings and the file of the auto reply's
recording are kept in `/server-settings.json` and shown again after a restart; the recording is read
from its file again.

The example sketch also sets up the auto reply (see [Tutorial](tutorial.md)): a call from the trunk
without an extension is answered with a recording, and the caller enters the extension. The recording is
chosen in Settings under **Auto reply recording**: **Choose file** opens a file dialog that lists the
folders and the WAV, MP3 and AAC files. The file is decoded with the Helix decoder of arduino-audio-tools
and converted to 8 kHz mono, and the first 30 seconds are kept. The label shows the file name and its
length, or why the file is not used. **Clear** removes the recording; then callers are only asked for
the extension. The Settings line shows whether the auto reply is on. It needs arduino-audio-tools
and codec-helix (see [Audio](audio.md)).

Tap **Apply** to use the values. Nothing is applied while a value is invalid, and the settings are
not stored, so they are entered again after a restart. See [Tutorial](tutorial.md) for how the
numbers and extensions route calls, and [User directory](user-directory.md) for how the numbers are
assigned.

**Self registration** (the switch on the Settings page, off by default) lets a phone create its
account the first time it registers, with the password it enters. Turn it on to set up new users from
their phones; see [Scope and limits](scope-and-limits.md).

```cpp
#include <TinySIP.h>
#include <TinyMaterialDesign.h>
#include <TinySIP/gui/GUI.h>

App<RGB565> app(board, guiTheme<RGB565>());  // board: the include of boards/
WiFiUDP udp;
SipServer server;
SipServerGUI<RGB565> gui(server);
SipSDMMCStorage storage;  // TinySIP/storage/SipSDMMCStorage.h: where the data is kept

void setup() {
  app.begin();
  server.begin(udp, 5060, "192.168.1.10");
  gui.setStorage(storage);
  gui.loadStorage(USERS_JSON, sizeof(USERS_JSON) - 1);   // the settings and accounts (SipServerFiles)
  gui.begin(app.screen(), Bounds(0, 0, app.width(), app.height()));
}
void loop() {
  server.loop();
  gui.update(millis());  // also saves what changed
  app.update();
}
```

The data is kept in the storage (see [Storage of the files](storage.md)); without one nothing is
saved.

The example starts with no accounts (`USERS_JSON` is an empty list).

`begin()` installs the server's registration and routing callbacks, so call it
after `server.begin()`. The GUI keeps its own list of registered users from the
registration callback, which also reports expired registrations.

The example `examples/SipServerGUI` runs on the ESP32 touch display and, with
`TINYMATERIALDESIGN_DIR` and `TINYGPU_DIR` set at configure time, in an SDL window on
the desktop. Like the telephone GUI, it needs an ESP32 with a display or the desktop
build. `tinysip_server_gui_screenshot` saves the screen to `server-gui.bmp` after 4 s
and exits. The screen shows the state of the clients that register while it runs.

## Screenshots

The pictures on this page come from the desktop build of `tests/gui_screenshot.cpp`. Each run
writes `server-gui.bmp` in the build folder (`build/tests`) and stops after `SCREENSHOT_MS`. The
environment variables pick the page and the content:

| Picture | Command (in `build/tests`) |
| --- | --- |
| `server-status.png` | `USERS=3 SERVER_PAGE=0 ./tinysip_server_gui_screenshot` |
| `server-menu.png` | `USERS=3 SERVER_PAGE=0 MENU=1 ./tinysip_server_gui_screenshot` |
| `server-settings.png` | `SERVER_PAGE=1 ./tinysip_server_gui_screenshot` |
| `server-info.png` | `SERVER_PAGE=2 ./tinysip_server_gui_screenshot` |
| `server-log.png` | `USERS=3 SERVER_PAGE=3 ./tinysip_server_gui_screenshot` |

`USERS=n` adds n accounts and registers them from the same process. The BMP files are converted to
PNG and kept in `docs/images/`. Run the commands one after another: each one uses UDP port 5060.
