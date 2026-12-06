# JSON storage (TinyJSON)

`SipServer` keeps its accounts and its registrations as JSON documents. The JSON
functions use [TinyJSON](https://github.com/pschatzmann/TinyJSON), a header-only
reader and writer. They are compiled only when `<TinyJSON.h>` can be found, so the
library works without it.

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

- `saveUsers(Print&)` writes the accounts (with their HA1). A `Print` can be `Serial`, a file or a buffer.
- `loadUsers(const char*, size_t)` adds the accounts of a document. It returns `false`
  for malformed JSON or a user that does not fit. Users read before the error are kept.
- `saveBindings(Print&)` writes the registrations that have not expired.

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
  this folder. The configure output says whether JSON storage is enabled.
- Arduino: install TinyJSON as a library. The `SipServer` example needs it and stops
  with an `#error` without it.
