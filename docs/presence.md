# Presence (SUBSCRIBE and NOTIFY)

A client can watch whether another user is online. The server keeps the subscription and
tells the watcher when the state changes. The state is the registration: a user is **open**
while it has a binding on the server and **closed** otherwise (RFC 3856 over RFC 6665, PIDF
body from RFC 3863).

To get the list of all users, use the [user directory](user-directory.md) instead.

## Client

```cpp
SipClient client;

void setup() {
  client.onPresence([](const String& user, bool open) {
    Serial.println(user + (open ? " is online" : " is offline"));
  });
  client.begin(udp, 5062, server, 5060, domain, user, password);
  client.subscribe("bob");       // watch bob
}

void loop() {
  client.loop();
}

// later
bool online = client.isPresenceOpen("bob");
client.unsubscribe("bob");
```

- `subscribe(user)` sends SUBSCRIBE at once. The subscription is renewed automatically at
  half of its lifetime (3600 s). Returns `false` when the buddy table is full
  (`TINYSIP_MAX_BUDDIES`, default 8).
- `onPresence(cb)` is called on every NOTIFY that carries a status, with the new state.
- `isPresenceOpen(user)` returns the last reported state.
- `unsubscribe(user)` sends SUBSCRIBE with `Expires: 0`.

## Server

Nothing to configure: `SipServer` answers SUBSCRIBE for the event `presence` and sends NOTIFY:

- at once after a SUBSCRIBE (the current state),
- when a user registers or unregisters, or its binding expires,
- when a subscription ends (`Subscription-State: terminated`), after an unsubscribe or after
  its lifetime.

Subscriptions are kept in a table of `TINYSIP_MAX_SUBSCRIPTIONS` (default 16) entries, shared
with the directory subscriptions. `subscriptionCount()` returns the number of active ones. When the table is
full a new subscription gets `503`. A phone that starts again does not unsubscribe first: it subscribes
with a new Call-ID. The server then replaces the subscription of the same phone (the same user, address
and port) to the same user or directory, so a restarted phone does not take a second entry until the
first one expires (up to 2 hours).

## Limits

- Only the basic status `open` / `closed`. No notes, devices or other event packages: a
  SUBSCRIBE for another event gets `489 Bad Event`.
- SUBSCRIBE and NOTIFY are sent over UDP without a retransmission of their own. A lost NOTIFY is
  repaired by the next change or by the renewal of the subscription.
- The server accepts SUBSCRIBE without digest authentication, so anyone who can reach the server
  can watch the presence of the registered users.
- No PUBLISH, and no presence of users in another domain.
