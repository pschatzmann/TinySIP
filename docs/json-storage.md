# JSON storage (TinyJSON)

`SipServer` keeps its accounts, its registrations and the text messages for offline users as JSON
documents. The JSON
functions use [TinyJSON](https://github.com/pschatzmann/TinyJSON), a header-only
reader and writer. TinySIP needs it.

## Documents

Accounts, written by `saveUsers()`. The server does not keep the passwords, only their digest
HA1 = MD5(name:realm:password) (RFC 2617), which is all it needs to check a digest response:

```json
{"realm":"tinysip","users":[{"name":"alice","ha1":"d4b41dc53c1282f54ff837ab1b5a26d6","extension":"100"}]}
```

`loadUsers()` reads that document, and also one written by hand with `password` in place of `ha1`
(the password is turned into the HA1 when it is read):

```json
{"users":[{"name":"alice","password":"alice-secret","extension":"101"},{"name":"bob","password":"bob-secret"}]}
```

A user has either `password` or `ha1`. `extension` is optional. Without it the server assigns the
number (see [User directory](user-directory.md)).

The HA1 is valid only for the realm it was made with. The realm is `TINYSIP_REALM` ("tinysip"), or
what `setRealm()` sets: a fixed name, not the server's address, so a new DHCP address does not
invalidate the accounts. `loadUsers()` refuses a document whose `realm` differs from the server's
when it has `ha1` entries. Call `setRealm()` before the accounts are added or loaded.

Registrations, written by `saveBindings()`. `expiresIn` is the remaining lifetime in seconds:

```json
{"bindings":[{"user":"bob","address":"10.0.0.5:5062","contact":"sip:bob@10.0.0.5:5062","expiresIn":3599}]}
```

Text messages kept for users that are offline (see [Text messages](text-messages.md)), in the file of
a `SipFileMessageStore`. The messages are only in this file, not in RAM; `id` is given by the store and
gives the order of delivery, `from` is the sender's From header as it is sent with the delivery:

```json
{"messages":[{"id":1,"user":"carol","from":"<sip:alice@tinysip>;tag=8f2c","text":"Lunch at 12?"}]}
```

```cpp
SipSDMMCStorage storage;  // see Storage of the files
SipFileMessageStore<SipStorage> messages(storage, "/server-messages.json");

void setup() {
  storage.begin();
  if (messages.begin()) server.setMessageStore(messages);  // otherwise the messages are kept in RAM
}
```

`SipServerFiles` does this, and reads and saves the other files of the server, for a sketch (see
[Storage of the files](storage.md#the-server)).

The store reads the file as a stream, one message at a time, so the RAM it needs does not grow with the
number of messages: the count, the last id, and the one message being read or delivered. Each change
(a message kept, delivered or dropped) writes the file again: to `path.tmp`, which then replaces the
file, so a power cut leaves the old or the new file, never half of one. `begin()` refuses a file that is
not a messages file; it is then left as it is and new messages get 480. `FS_T` is a `SipStorage` (SD_MMC,
SD, a SMB share or a FTP server, see [Storage of the files](storage.md)) or any file system with
`open`, `exists`, `remove` and `rename` (SD_MMC, SD or LittleFS on the ESP32, the directory of the
emulator on the desktop).

## Usage

```cpp
#include <TinySIP.h>

const char USERS_JSON[] = "{\"users\":[{\"name\":\"alice\",\"password\":\"alice-secret\"}]}";

SipServer server;

void setup() {
  server.begin(udp, 5060, "192.168.1.10");
  if (!server.loadUsers(USERS_JSON, sizeof(USERS_JSON) - 1)) {
    Serial.println("bad user document");
  }
  server.onRegistration([](const String&, bool, IPAddress, uint16_t) {
    server.saveBindings(Serial);   // the current registrations as JSON
  });
}
```

- `saveUsers(Print&)` writes the accounts (with their HA1). A `Print` can be `Serial`, a file or a buffer.
- `loadUsers(const char*, size_t)` adds the accounts of a document. It returns `false`
  for malformed JSON or a user that does not fit. Users read before the error are kept.
- `saveBindings(Print&)` writes the registrations that have not expired.
- `setMessageStore(store)` sets where the text messages for offline users are kept: a
  `SipFileMessageStore` (a JSON file) or the default `SipRamMessageStore` (lost at a restart).

The fields of a user may come in any order. A name is at most 63 bytes; a user with a longer name is refused.

## Limits and notes

- User names, passwords and HA1 values are read up to `TINYSIP_JSON_TEXT_MAX` bytes (default 64)
  after JSON escapes are decoded. Longer values make `loadUsers()` fail.
- No password is stored: `addUser()`, `addAccount()` and `loadUsers()` keep only HA1, and
  `checkPassword(user, password)` compares a password with it. The HA1 is still a secret: whoever
  has it can register as that user (on this realm), so the document is only as safe as the place it
  is kept. The example sketches rewrite a users file that has passwords in it right after reading it.
- The digest is made with the account's spelling of the name: a phone must register with the name
  as the account has it ("alice", not "Alice"). The other lookups of user names ignore case.
- With self-registration on, accounts created by devices are added to the same table and
  appear in `saveUsers()`.
- Registrations are not persisted: `saveBindings()` is a snapshot, and devices register again after a restart.

## Build

- Desktop CMake: TinyJSON is found at `TINYJSON_DIR`, or at `../TinyJSON` next to
  this folder; without it the configure stops with an error.
- Arduino: install TinyJSON as a library, as the other required ones (see the README).
