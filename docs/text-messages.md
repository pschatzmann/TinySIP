# Text messages (MESSAGE)

A `SipClient` sends and receives short text messages with the SIP MESSAGE request (RFC 3428).
They are routed like calls: a name or a number goes through the server, and `user@address[:port]`
goes straight to that phone. Without a server, only the address form works.

```cpp
client.onMessage([](const String& from, const String& text) {
  Serial.println(from + ": " + text);
  client.sendMessage(from, "got it");          // from is where an answer goes
});
client.onMessageResult([](const String& target, int code) {
  Serial.println("to " + target + ": " + String(code));  // 200: delivered
});

client.sendMessage("bob", "Lunch at 12?");      // through the server, by name
client.sendMessage("102", "Lunch at 12?");      // ... or by number
client.sendMessage("bob@192.168.1.23:5062", "Lunch at 12?");  // straight to the phone
```

## Sending

`sendMessage(target, text)` returns `false` when the client is not started, the target cannot be
used (a plain name without a server), or the text is empty or longer than `TINYSIP_MAX_TEXT_BYTES`
(800 bytes). The text is sent as `text/plain;charset=UTF-8`. Messages can be sent during a call; they
make no dialog and do not change the call state.

The result comes later through `onMessageResult(target, code)`:

| Code | Meaning |
|---|---|
| 200 | delivered |
| 202 | the user is not registered now: the server keeps the message and delivers it when the user registers |
| 404 | the server has no such user or number |
| 480 | the user is not registered and the server's message store is full |
| 415 | the other side does not take the content |
| 408 | no answer within 64 × T1 (32 s), e.g. the address is wrong or the phone is off |

The request is retransmitted over UDP like any other (T1 doubling up to T2) until it is answered.

## Receiving

`onMessage(from, text)` is called once for each message. `from` can be passed to `sendMessage()` as it
is to answer: the user's name when the message came through the server, `user@address:port` when it
came straight from a phone (a MESSAGE carries no Contact, so the address is the one the message came
from).

- A retransmitted message (the same Call-ID and CSeq, sent again because the 200 OK was lost) is
  answered again but not delivered a second time. The client remembers the last 8 messages for this.
- Only `text/plain` (or no Content-Type) is taken; anything else gets 415 with `Accept: text/plain`.

## The server

The server forwards a MESSAGE as it forwards an INVITE: to the registered user with that name or
number, or to the trunk for other numbers. The server does not check who sends a message, as for
calls.

**Messages for users that are offline.** A MESSAGE for an account that is not registered is kept
(`TINYSIP_MAX_STORED_MESSAGES`, 16 by default, for all users together) and answered with 202 Accepted.
When the user registers, the server sends it the messages that are waiting, one after the other in the
order they came, with the original sender in From, so `onMessage()` gets the sender's name and the
answer goes back through the server. Up to `TINYSIP_MAX_MESSAGE_DELIVERIES` (4) users get their
messages at the same time; the others get them at their next registration.

A stored message older than `TINYSIP_STORED_MESSAGE_MAX_AGE_S` (7 days by default, 0 keeps them) is
dropped: the server checks once a minute and before a delivery. The age needs the clock (`SipClock`:
NTP on the ESP32, see [Configuration](configuration.md)): while it is not set nothing expires, and a
message stored without a time never does.

- A delivery is sent again (T1 doubling up to T2) until the phone answers. The message is removed
  when the phone takes it (2xx) or refuses it for good (e.g. 415). After 408, 480, 486 or 503, or with
  no answer within 64 × T1, it is kept and sent again at the next registration (a phone registers
  again every hour, or sooner after a restart).
- A retransmission of the MESSAGE (its 202 was lost) gets the same 202 and is stored once.
- When the store is full, the sender gets 480. Deleting the account drops its messages
  (`removeAccount()`); `storedMessageCount()` tells how many are waiting.

## Limits

- Where the messages are kept is the server's `SipMessageStore`. By default (`SipRamMessageStore`)
  they are in RAM and a restart loses them. The server examples use a `SipFileMessageStore`: the
  messages are only in the JSON file `/server-messages.json` in the storage of the server (see [Storage of the files](storage.md)), survive a restart, and
  need RAM only for the message being delivered (see [JSON storage](json-storage.md)). There is no
  expiry; a message waits until its user registers or the account is deleted.
- A message is stored only when the server knows the user is offline. If the phone went away while its
  registration is still valid, the message is forwarded to it and the sender gets 408.
- Direct messages (without a server) are not stored: the phone must be on.
- The text must fit one UDP datagram with the headers (`TINYSIP_MAX_MESSAGE_SIZE`, 1500 bytes), so it
  is limited to `TINYSIP_MAX_TEXT_BYTES`.
- The sender's name is what its From header says: it is not authenticated. The phone's
  **Calls: contacts** setting applies to calls, not to messages.
- The telephone screen shows the messages on its Messages tab (see
  [Text messages on the telephone screen](text-messages-gui.md)); they are kept in RAM there.
