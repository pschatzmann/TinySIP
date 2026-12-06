# mDNS discovery

A `SipServer` can advertise itself on the local network as `tinysip._sip._udp.local`
(RFC 6762 / 6763). Clients find the address and port without a fixed server address.

The records are made and read with [TinyMDNS](https://github.com/pschatzmann/TinyMDNS), a header-only
mDNS / DNS-SD library that runs on the boards (any Arduino UDP, such as WiFiUDP) and on the desktop
(the Arduino-Emulator). TinySIP does not contain an mDNS implementation of its own. On the desktop,
CMake finds TinyMDNS from `TINYMDNS_DIR`, else from the sibling folder `../TinyMDNS`.

## Server

```cpp
WiFiUDP mdnsUdp;
server.begin(udp, 5060, WiFi.localIP().toString());  // the domain is the server address
server.advertise(mdnsUdp, "tinysip");                 // answers queries in server.loop()
```

`advertise()` needs a separate UDP object (it joins the multicast group 224.0.0.251:5353).
The address advertised is the server's domain, so the domain must be an IP address.

## Client

```cpp
WiFiUDP mdnsUdp;
TinyMDNS finder(mdnsUdp, WiFi.localIP());   // our address: it joins the multicast group
if (finder.begin("tinysip-finder")) {
  for (int attempt = 0; attempt < 5; attempt++) {
    int n = finder.queryService("sip", "udp", 1000);   // asks, and blocks for 1 s while the answers come
    bool found = false;
    for (int i = 0; i < n && !found; i++) {
      if (finder.instanceName(i) == "tinysip._sip._udp.local") {
        IPAddress server = finder.IP(i);
        uint16_t port = finder.port(i);
        found = true;
      }
    }
    if (found) break;
  }
  finder.end();
}
```

`queryService()` blocks for the time it is given. The loop above asks in 1 s queries, at most 5 s in
all, and stops as soon as the server is found. The names of the results are the full instance names
(`tinysip._sip._udp.local`), so compare them with the name you advertised.

A sketch with a screen should not block. `startQueryService()` sends the query and returns at once;
`pollQueryService(0)` reads the answers that have arrived and returns the number of results so far.
Calling `startQueryService()` again repeats the query (one may be lost) and keeps the answers.
`stopQueryService()` ends it.

```cpp
finder.startQueryService("sip", "udp");     // in setup, or when the search starts
// in loop():
int n = finder.pollQueryService(0);         // no wait
if (n == 0 && millis() - lastQuery > 1000) { finder.startQueryService("sip", "udp"); lastQuery = millis(); }
```

The telephone GUI searches this way (`Telephone::startServerSearch()` and `pollServerSearch()`): the
query goes out once a second, the answers are read on each `update()`, and after
`TINYSIP_SERVER_DISCOVERY_MS` (3 s) without an answer the phone starts in direct mode. The screen
and the SIP packets are not held up while it searches.

## Phones on the network

A phone finds the other phones of the local network with the same multicast packets, on the service
`_sipphone._udp.local`. It does this in the background, so the sketch's `loop()` is not blocked.

**How it works**

- Each phone answers a query for `_sipphone._udp.local` with four records: PTR (the service), SRV
  (the SIP port), TXT (`number=<phone number>`) and A (the address of `<user>.local`).
- Each phone sends that query itself every *interval* (2 s by default, see
  [Setting the interval](#setting-the-interval)), and at once when the user chooses **Discover**. It
  also announces itself when it starts (three times, one second apart) and when its number changes.
  The others keep these announcements, and the answers to the queries of any phone, so a phone that
  starts is listed within a second, not one interval later.
- A phone that answers is put in the phone's list with the discovery source: name, number, address
  and port. The list is the one address list of the phone (see [Telephone GUI](telephone-gui.md)).
  The discovery source is removed from a phone that has not answered for five intervals, and at least
  10 s (`PhoneDiscovery::expireMs()`). So with the default 2 s, a phone is dropped after 10 s, which
  is five missed queries: a few lost packets do not remove a phone.
- The phone's own answers are not listed. The number is the one of the settings page (**Number**);
  it is empty when none is set.
- **Names must be unique.** When another phone (another address, or another port on the same address)
  announces this phone's name, case ignored, the one with the higher address:port stops announcing it.
  Both phones make the same decision, so the other phones list one phone with that name and the
  calls for it reach that phone only. The phone that gave way logs an error and its status line reads
  **Name used by &lt;address&gt;** (`discovery.nameConflict(other)` tells which phone has the name). It can
  still call out; it announces itself again when the discovery starts again, e.g. after a new user
  name is saved. TinyMDNS helps here: a phone hears its own answers from the multicast group, and
  they do not replace another device's records of the same name in the query results.

**The code**

`PhoneDiscovery` keeps no list of its own. It owns one `TinyMDNS` (the phone's name,
number and SIP port) and runs it in the background task: the task answers the queries of the others
(`update()`) and, once per interval, starts a new round with `startQueryService()`. Each pass reads
the answers that have arrived (`pollQueryService(0)`, no wait) and reports each phone once per round,
as soon as its answer is complete. It reports what it hears through callbacks that run in the
background task:

| Callback | When | The telephone GUI does |
|---|---|---|
| `onHeard(phone)` | a phone answered | `contacts.discovered(phone, now)` |
| `onTime(now)` | once per pass of the task | `contacts.expireDiscovered(now, expireMs())` |
| `onStop()` | `end()` | `contacts.forgetDiscovered()` |

The list (`ContactList`) takes a `LockGuard` on each update, so the task and the GUI never change it at
the same time. The callbacks are set by `TelephoneGUI::attachDiscovery(&discovery)` (the screen calls it
in its `begin()`) before `discovery.begin()`.

```cpp
PhoneDiscovery discovery;
phone.attachDiscovery(&discovery);                  // the screen lists the phones it hears (its begin() does this)
discovery.begin(discoveryUdp, "alice", "101", localAddress, 5062);  // name, number, address, SIP port
discovery.setNumber("101");                         // when the number changes, e.g. from the server
```

A phone that is not in the list can still be called by its address: `user@address:port`.

### Setting the interval

```cpp
discovery.setInterval(60000);   // ask the phones once a minute
```

The interval is kept between 500 ms and one hour (3600000 ms); a value outside that range is set to
the nearest limit, with a warning in the log. The default is 2000 ms. It can be changed while the
discovery runs, and the next query follows the new value. The expiry follows the interval, so the
list stays right when the interval is long: `expireMs()` is five intervals, and at least 10 s.

`Discover` in the Contacts menu still asks at once, whatever the interval.

The example sketch sets it with `DISCOVERY_INTERVAL_MS` (default 2000).

**Traffic.** Each phone sends one query per interval, and every other phone answers it. With N phones
and interval T, the network carries N/T queries and N×(N−1)/T answers per second, all small multicast
packets:

| Interval | Phones | Queries per second | Answers per second | Phone dropped after |
|---|---|---|---|---|
| 2 s (default) | 10 | 5 | 45 | 10 s |
| 10 s | 10 | 1 | 9 | 50 s |
| 60 s | 10 | 0.17 | 1.5 | 5 min |
| 60 s | 30 | 0.5 | 14.5 | 5 min |

A long interval reduces traffic. A new phone is seen at once when it starts (its announcement), but if
that announcement is lost it is seen at the next query, up to one interval later. A phone that has gone
stays listed for five intervals. Use **Discover** for an immediate answer.

Needs arduino-audio-tools (the Task and Mutex classes) and TinyMDNS.

## Notes

- TinyMDNS works with any UDP object that can join a multicast group (WiFiUDP on the boards, the
  emulator on the desktop). It is not ESPmDNS or LEAmDNS, so the same code runs on every board the
  library supports, the RP2040 included, and on the desktop.
- The server answers the `_sip._udp` service and the phones answer `_sipphone._udp`. A phone's
  name is also its `.local` host name.
- Several processes on the same desktop can share port 5353 (`SO_REUSEADDR`).
