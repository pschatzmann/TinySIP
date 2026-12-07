# Scope and limits

## Transport and signalling

- UDP transport only. No TCP, no TLS, no SIP over WebSocket.
- One call at a time per `SipClient`; a second INVITE gets 486 Busy Here.
- No session timers, no re-INVITE. Text messages (MESSAGE, RFC 3428) are sent and received by
  `SipClient`; the server keeps the messages for users that are offline (in RAM), see
  [Text messages](text-messages.md).
- Without a server the phones call each other directly (`user@address`); there is no server-side
  routing, and a direct phone has no directory. Phones on the LAN are found by mDNS
  (`_sipphone._udp.local`), see [mDNS discovery](mdns-discovery.md).
- Transactions are simplified: UDP retransmission with T1/T2, and a 64 × T1 timeout. The server
  answers a retransmitted request with the answer it gave, and retransmits a forwarded INVITE to the
  callee itself (the caller stops when it has the server's 100 Trying) until the callee answers; with
  no answer after 64 × T1 the caller gets 408. A forwarded INVITE that rings stays open for
  `TINYSIP_INVITE_TIMEOUT_MS` (Timer C, 185 s) after each provisional response. Other forwarded requests
  are retransmitted by their sender.
- Local address: set it with `setLocalAddress()` on devices (default `127.0.0.1`).

## Transfer

- Blind transfer only (REFER with `Refer-Sub: false`). No attended transfer (Replaces), and no
  progress NOTIFYs to the transferor.
- The transferee ends its call with the transferor before it dials the target, because a client
  holds one call. If the target does not answer or cannot be reached, the other party is left
  without a call.
- The server forwards a REFER only from the address its From user is registered from (403
  otherwise), and the phone takes it only from the other party of its call: the Call-ID and both
  tags of the dialog, from the server (or, in a direct call, from the other phone). Anyone who can
  send from the registered address is still trusted: there is no authentication of in-call requests.

## Presence and directory

- Presence is limited to open / closed, see [Presence](presence.md).
- The user directory shows every account name and number to any client that can reach the server,
  and SUBSCRIBE is not authenticated. Meant for a trusted network. See [User directory](user-directory.md)
  for the limits of the document (field length, field order).
- A server without the directory (another SIP server) answers 489; the telephone GUI then keeps its
  own contacts, which live in RAM only (see [Telephone GUI](telephone-gui.md#contacts-kept-in-the-phone)).

## Accounts and registration

- REGISTER is open by default; `setAuthRequired(true)` makes it digest-authenticated. INVITE is
  never authenticated.
- Self-registration is on by default (`setSelfRegistration(true)` on the server and the client; with
  digest authentication) and lets a device create its account with its own password. The server
  answers the REGISTER of an unknown account with 403 and `X-TinySIP-Self-Registration: on`; only
  then does the client register again, once, with the password in plain text in the
  `X-TinySIP-Password` header. The REGISTER of an existing account never carries it. Use
  self-registration on a trusted network only.
- Accounts are stored in RAM, with the digest of the password (HA1), not the password. Save them with
  `saveUsers()` (see [JSON storage](json-storage.md)). The digest realm is a fixed name
  (`TINYSIP_REALM`, "tinysip"; `setRealm()`), not the server's address. A phone registers with the
  name as the account spells it.
- Registrations are not stored; devices register again after a restart.
- Numbers are assigned by the server (lowest free, with the extension length), see
  [User directory](user-directory.md#numbers).

## Trunk and outside calls

- The server handles one domain and routes by the user part of the Request-URI. Calls to numbers
  that no user has go to a trunk (another SIP server or a provider) if one is set. The trunk
  challenge is answered with the trunk account.
- Calls from the trunk select a user by the extension after the trunk number, or go to the
  receptionist. The provider must deliver the extra digits; see [Tutorial](tutorial.md).
- Trunk settings are not stored.
- No caller ID for outside calls: the number shown to the outside is not the user's own number yet.
- No media in the server: the phones talk to each other, or to the provider, directly. The auto
  reply is the exception (below).

## Auto reply

Needs arduino-audio-tools (see [Audio](audio.md)).

- One call at a time. The auto reply accepts G.711 (PCMU or PCMA) and uses the same codec on both legs
  (G.722 is not offered to it). Calls between phones are forwarded with any codec the phones agree on.
- DTMF is decoded from the audio only (in-band tones). RFC 2833 / RFC 4733 key events are not
  decoded.
- The recording is played once. The server does not record calls.
- The recording can be WAV, MP3 or AAC of any rate and channel count (decoded with codec-helix,
  converted to 8 kHz mono). Only the first 30 seconds are played. The file may be up to 8 MB,
  because it is read into memory.
- The trunk settings and the recording are set again after a restart.

## Network

- Requests are sent back to the source address of the client's REGISTER (NAT friendly).
