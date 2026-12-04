# JSON storage (TinyJSON)

`SipServer` keeps its accounts and its registrations as JSON documents. The JSON
functions use [TinyJSON](https://github.com/pschatzmann/TinyJSON), a header-only
reader and writer. They are compiled only when `<TinyJSON.h>` can be found, so the
library works without it.

## Documents

Accounts, read and written by `saveUsers()` and `loadUsers()`:

```json
{"users":[{"name":"alice","password":"alice-secret","extension":"101"},{"name":"bob","password":"bob-secret"}]}
```

`extension` is optional. Without it the server assigns the number (see [User directory](user-directory.md)).

Registrations, written by `saveBindings()`. `expiresIn` is the remaining lifetime in seconds:

```json
{"bindings":[{"user":"bob","address":"10.0.0.5:5062","contact":"sip:bob@10.0.0.5:5062","expiresIn":3599}]}
```

## Usage

```cpp
#include <TinySIP.h>   // with TinyJSON installed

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

- `saveUsers(Print&)` writes the accounts. A `Print` can be `Serial`, a file or a buffer.
- `loadUsers(const char*, size_t)` adds the accounts of a document. It returns `false`
  for malformed JSON or a user that does not fit. Users read before the error are kept.
- `saveBindings(Print&)` writes the registrations that have not expired.

The fields of a user may come in any order. A name is at most 63 bytes; a user with a longer name is refused.

## Limits and notes

- User names and passwords are read up to `TINYSIP_JSON_TEXT_MAX` bytes (default 64)
  after JSON escapes are decoded. Longer values make `loadUsers()` fail.
- Passwords are stored as plain text, as with `addUser()`. The document is only as
  safe as the place it is kept.
- With self-registration on, accounts created by devices are added to the same table and
  appear in `saveUsers()`.
- Registrations are not persisted: `saveBindings()` is a snapshot, and devices register again after a restart.

## Build

- Desktop CMake: TinyJSON is found at `TINYJSON_DIR`, or at `../TinyJSON` next to
  this folder. The configure output says whether JSON storage is enabled.
- Arduino: install TinyJSON as a library. The `SipServer` example needs it and stops
  with an `#error` without it.
