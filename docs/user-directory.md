# User directory

A phone can ask the server for the list of its accounts: each name, the number it can be
called by, and whether the user is registered now. The phone does not need the names in
advance, and the list updates by itself when it changes.

## How it works

The phone subscribes to the address `sip:directory@<domain>`:

| Step | Message | Meaning |
| --- | --- | --- |
| 1 | SUBSCRIBE sip:directory@domain (Event: directory, Accept: application/json) | the phone asks for the list |
| 2 | 200 OK (Expires) | the server accepts the subscription and gives its lifetime |
| 3 | NOTIFY (application/json) | the server sends the current list |
| 4 | 200 OK | the phone confirms the NOTIFY |
| 5 | NOTIFY | sent again on every change: an account is added, a number changes, a user registers or unregisters |

The phone renews the subscription at half of its lifetime (3600 s by default). A subscription
that the server ends, or that failed, is requested again after 30 s.

The directory is a SIP subscription, not an RFC 4662 resource list: the body is a JSON document.

## The document

```json
{"version":12,"users":[{"name":"alice","number":"101","online":true},
                       {"name":"bob","number":"102","online":false}]}
```

| Field | Meaning |
| --- | --- |
| `version` | counts the changes of the directory; it goes up with every NOTIFY that carries a change |
| `users[].name` | the user name (the part before the `@` in its address) |
| `users[].number` | the extension the user is called by on this server, e.g. `101`; empty if none |
| `users[].online` | `true` while the user is registered at the server |

## Numbers

The server assigns the numbers, the phone never sends one.

- An account added to the server gets the **lowest free number** with as many digits as the
  server's extension length (`setExtensionLength()`, three by default). The first account gets
  `100`, the next `101`, and so on.
- An extension given to the account replaces that number: in the account document
  (`"extension": "101"`), or with `server.setExtension(user, "101")`. A number that another
  account already has is refused (`setExtension` returns `false`).
- The numbers are the same ones the server uses for routing, so a user who dials `101` on the
  server's own phones reaches that account. See [Tutorial](tutorial.md) for the calls from outside.

Changing the extension length changes the numbers of new accounts only. Existing numbers stay.

## Phone (SipClient)

```cpp
SipClient client;

void setup() {
  client.onDirectory([](const std::vector<SipClient::UserEntry>& users) {
    for (const auto& u : users) {
      Serial.println(u.name + " " + u.number + (u.online ? " online" : " offline"));
    }
  });
  client.begin(udp, 5062, server, 5060, domain, user, password);
  client.subscribeDirectory();   // once; the NOTIFYs keep the list current
}
```

- `subscribeDirectory()` sends the SUBSCRIBE. Calling it again while subscribed changes nothing.
  It returns `false` in direct mode (no server).
- `onDirectory(cb)` is called with the whole list on every NOTIFY.
- `SipClient::UserEntry` has `name`, `number` and `online`.

The telephone GUI subscribes after it registers, and shows the list on its Contacts page
(see [Telephone GUI](telephone-gui.md)).

If the server has no directory, the phone is told so: `onDirectoryUnsupported()` is called and the
subscription is not retried. The telephone GUI then keeps its own contacts (see
[Telephone GUI](telephone-gui.md#contacts-kept-in-the-phone)).

## Server (SipServer)

Nothing to configure for the directory itself. The document is written with TinyJSON (see
[JSON storage](json-storage.md)). A server that has no directory (another SIP server) answers a
SUBSCRIBE to it with `489 Bad Event`.

- `setExtension(user, digits)` and `extensionOf(user)` set and read the numbers.
- `setExtensionLength(digits)` sets how many digits new numbers have.
- The server GUI shows the number after each registered user's name, e.g. `alice (101)`.

## Limits

- Anyone who can reach the server can read the directory: names and numbers are not
  protected, and SUBSCRIBE is not authenticated. Use it on a trusted network.
- A user name is at most 63 bytes: the server refuses longer names (`addUser()` returns false).
  The number and the fields of an entry may come in any order.
- The whole directory must fit in one message of `TINYSIP_MAX_MESSAGE_SIZE` (1500) bytes, the
  size the phone receives. Each user takes about 40 bytes plus its name, and the SIP headers take
  about 400, so 16 users with short names fit. A larger directory is not sent: the server logs an
  error, and the phones keep the list they had.
- Only the list of accounts is sent. Presence of one user is subscribed separately
  (see [Presence](presence.md)).
