# Storage of the files

The telephone keeps its settings, its contacts and its text messages in files. The server keeps its
settings, its accounts, its registrations and the text messages for users that are offline in files.
Where these files are kept is a `SipStorage` that the sketch creates and assigns. There is no
default: without a storage nothing is saved, and the data is kept in RAM only (a warning is logged).

| Storage | Header | Where | Needs |
|---|---|---|---|
| `SipSDMMCStorage` | `TinySIP/storage/SipSDMMCStorage.h` | the SD card on the SD_MMC pins (ESP32); a directory of the computer in the emulator (`SD_MMC_ROOT`, default the working directory) | |
| `SipSDStorage` | `TinySIP/storage/SipSDStorage.h` | an SD card on SPI (the SD library) | |
| `SipSMBStorage` | `TinySIP/storage/SipSMBStorage.h` | a Windows share: Windows, macOS, Samba, a NAS or a TinySMB server | [TinySMB](https://github.com/pschatzmann/TinySMB) |
| `SipFTPStorage<ClientType>` | `TinySIP/storage/SipFTPStorage.h` | a FTP server | [TinyFTP](https://github.com/pschatzmann/TinyFTP) |
| `SipFSStorage<FS_T>` | `TinySIP/storage/SipStorage.h` | any file system with the API of the Arduino FS (e.g. LittleFS) | |

Each storage has its own header, so a sketch only needs the libraries of the storage it uses.

## The telephone

```cpp
#include <TinySIP.h>
#include <TinySIP/gui/GUI.h>
#include <TinySIP/storage/SipSDMMCStorage.h>

Telephone telephone(board.microphone(), board.speaker());
SipSDMMCStorage storage;  // 1-bit mode, mounted at /sdcard

void setup() {
  board.configure(storage);              // the pins of the board's SD card (boards/)
  telephone.setStorage(storage);         // before begin()
  telephone.setStorageFolder("/phone");  // optional: default the root
  telephone.begin();                     // or gui.begin(...)
}
```

The files are `config.json`, `contacts.json` and `messages.json` in the folder. The folder and its
parents are made when a file is written.

A storage on the network (SMB, FTP) is read once the Wi-Fi is connected: `begin()` does not wait for
it, and the first `setWifiConnected(true)` reads the settings, the contacts and the messages before the
SIP client starts. The view is told about the change.

```cpp
#include <TinySIP/storage/SipSMBStorage.h>

WiFiClient smbConnection;
SipSMBStorage storage(smbConnection, "192.168.1.10", "phone", "user", "password");  // \\192.168.1.10\phone
```

```cpp
#include <TinySIP/storage/SipFTPStorage.h>

SipFTPStorage<WiFiClient> storage(IPAddress(192, 168, 1, 10), "user", "password");
```

In TinyOS the phone uses the storage of TinyOS (`TinyOS::setFileSystem()`), in `/.tinyos/phone`;
`PhoneService::setStorage()` picks another one.

## The pins

The board classes (`src/TinySIP/boards/`) know the pins of their SD card:
`board.configure(storage)` sets them on a `SipSDMMCStorage` or `SipSDStorage` (see
[Boards](telephone-gui.md#boards)). Without a board file the sketch sets them itself:
`storage.setPins(clk, cmd, d0, d1, d2, d3)` for SD_MMC (1-bit mode by default, `setMode1Bit(false)`
for 4 bits), `storage.setPins(sck, miso, mosi, cs)` for SD on SPI. The pins are applied in `begin()`,
before the card is mounted.

## The server

`SipServerFiles` reads and saves the server's data, so the sketch does not do it itself:

```cpp
#include <TinySIP.h>
#include <TinySIP/storage/SipSDMMCStorage.h>

SipServer server;
SipSDMMCStorage storage;
SipServerFiles files(server, storage);

void setup() {
  server.begin(udp, TINYSIP_DEFAULT_PORT, address);
  files.begin(USERS_JSON, sizeof(USERS_JSON) - 1);  // the accounts of the first start
}

void loop() {
  server.loop();
  files.saveChanges();  // what changed: settings, accounts, registrations
}
```

The settings file has the switches, the trunk (server, user, password, number), the extension length,
the receptionist and the file of the auto reply's recording; it is written when one of them changes.
The files are `/server-settings.json`, `/server-users.json`, `/server-registrations.json` and
`/server-messages.json` (see [JSON storage](json-storage.md)). `SipServerGUI` uses `SipServerFiles`
too: `gui.setStorage(storage)` and `gui.loadStorage(users, length)`.

## The interface

A `SipStorage` has `begin()`, `exists()`, `open(path, "r" | "w")`, `remove()`, `mkdir()` and
`rename()`, and the helpers `readFile(path, text)` and `writeFile(path, save)`. `open()` returns a
`SipFile`, a `Stream`. `needsNetwork()` is true for SMB and FTP. A new storage implements these
methods. Without a `rename()` of its own the file is copied and the original removed.

## Notes

- **SD**: the SD library takes `FILE_READ` and `FILE_WRITE`. `FILE_WRITE` appends on some boards, so
  an old file is removed before it is written. `SipSDStorage(-1)`: the sketch begins SD itself, e.g.
  with its own SPI pins.
- **SD_MMC**: the pins are set before the card is mounted (see [The pins](#the-pins)):
  `SD_MMC.setPins()` fails afterwards.
- **SMB**: the client connects in `begin()` and connects again when the connection was lost. An
  empty user logs in as a guest.
- **FTP**: TinyFTP's client has no `exists()` and no `rename()`. `SipFTPStorage` sends the commands
  itself: `exists()` is `SIZE` (true for files only), `rename()` is `RNFR` and `RNTO`, and `mkdir()`
  takes "550" (the directory exists) as success. The server must have `SIZE`, as TinyFTP's
  server and most others do.
- The text messages are rewritten with each change (to `path.tmp`, then renamed). On a network
  storage each change takes a few round trips.

## Tests

`tests/test_storage.cpp` (`tinysip_storage_test`) checks each storage the same way: files in folders
that are made, read back, replaced, renamed and removed, and the message history. The SMB and FTP tests
run a TinySMB and a TinyFTP server in a thread, reached through the in-memory network of the TinyFTP
tests. It also checks the telephone with a storage, without one, and with a network storage that is
read once the Wi-Fi is up, and `SipServerFiles`. It is built when `../TinySMB` and `../TinyFTP` are
found (or `TINYSMB_DIR` and `TINYFTP_DIR`).
