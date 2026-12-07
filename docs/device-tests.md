# Call tests on the network and on the device

The unit tests (`build/tests/tinysip_tests`) run everything in one process over the loopback
interface. `tests/call_scenarios.py` goes further: real phones call each other over the LAN,
desktop phones and, optionally, an ESP32-S3 with the telephone screen. It was written to catch calls
that do not ring, or ring without the caller seeing it, after a call was rejected, cancelled or ended
and the other side calls back.

## What it runs

Each scenario: phone A calls phone B, B must ring and A must show *ringing*. The call ends in one of
three ways, then B calls A back, at once or after 1 s, and the call back must ring on both sides
too.

| Ending | What happens |
|---|---|
| reject | B rejects the call |
| cancel | A hangs up while B rings |
| ended | B answers, the call is connected, B hangs up |

The pairs are alice→bob (two desktop phones), and with a device alice→esp and esp→alice. Each pair
runs the 3 endings with both pauses, `--rounds` times (3 by default).

## The phones

- **Desktop phones**: `build/tests/tinysip_phone_agent` (`tests/phone_agent.cpp`), a SipClient that
  takes commands on stdin (`call`, `answer`, `reject`, `hangup`, `state`) and prints its events
  (`READY`, `REG`, `STATE`). The script starts two of them, alice (port 5071) and bob (5072).
- **The device**: `tests/device/TelephoneSerialTest` is the TelephoneGUI example (screen, settings,
  audio) with the same commands on the serial port, plus `login <user> <password> [server]`, `ip`
  and `log debug|info|warn`. It reports `SLOW <part> <ms>` when a part of `loop()` takes 150 ms or
  more, because the SIP packets wait during that time.
- **The server** (with `--server`): the desktop SipServer example (`build/examples/SipServer`),
  started in a temporary directory with the accounts alice, bob, carol and esp.

## Running it

```sh
cmake --build build --target tinysip_phone_agent SipServer
python3 tests/call_scenarios.py --server       # two desktop phones through the server
python3 tests/call_scenarios.py                # two desktop phones, direct calls
```

With the ESP32-S3:

1. Flash `tests/device/TelephoneSerialTest` (e.g. with `arduino-cli compile --upload`). With
   `WIFI_SSID` left as `"your-ssid"` the sketch calls `WiFi.begin()` without arguments and joins the
   network the board used last (the ESP32 keeps it in flash, e.g. from the TelephoneGUI example), so
   no password has to be written into the sketch.
2. Run the script with the serial port:

```sh
python3 tests/call_scenarios.py --server --device /dev/ttyACM0
python3 tests/call_scenarios.py --device /dev/ttyACM0 --rounds 10 --device-log debug
```

| Option | Meaning |
|---|---|
| `--server` | start the desktop SipServer; without it the phones call each other directly |
| `--device PORT` | the serial port of the ESP32-S3 with TelephoneSerialTest |
| `--rounds N` | repetitions of each scenario (default 3) |
| `--ring-timeout S` | seconds until a call must ring (default 5) |
| `--slow MS` | a delay in each loop of the desktop phones, as a slow device has (default 1) |
| `--device-log LEVEL` | the SIP log of the device: `debug` (every packet), `info` or `warn` |
| `--ip ADDR` | the address of this computer (default: its LAN address) |

The script prints each failure with the last events of the phones involved, then
`N of M scenario(s) passed`, and exits with 0 only when all passed. The complete log of each phone
(commands, events, device log) and the server's log are kept in the work directory it names at the
end (`/tmp/tinysip-calls-*`).

## Audio in a call

The agents and the device can also check the audio of a call (not part of `call_scenarios.py`):

- `AGENT_AUDIO=1` gives an agent audio: it sends a 440 Hz tone in real time and counts what it plays.
  `AGENT_RTP_PORT` sets its RTP port (two agents on one computer need two), and `AGENT_G722=0` keeps it
  to G.711. The command `media` answers
  `MEDIA pt=9 rate=16000 sent=502 received=500 lost=0 late=0 dropped=0 heard=9900 level=22`: the codec
  (9 is G.722, 0 PCMU), the packets, the jitter buffer's counters, the milliseconds of audio played and
  their level.
- TelephoneSerialTest has `media` too
  (`MEDIA pt=9 sent=500 received=497 lost=2 late=0 dropped=5 echo=0 worst_us=1124/7148/12043 heap=...`,
  `worst_us`: the longest time of reading the packets, playing and capturing in `SipMedia::loop()`) and
  `echo on|off` (the echo cancellation from the next call on; not saved). `media` also gives `skipped` (the
  microphone's samples skipped because the audio fell behind), `busy_ms` (the time the audio worked
  during the call), `task` (1: the audio runs in its own task) and `stack_free` (the task's stack never
  used). For G.722, build it with
  `--build-property "compiler.cpp.extra_flags=-DTINYSIP_USE_G722=1"`.

A call of 10 s between an agent and the ESP32-S3 through the server should show about 500 packets
each way, with `lost` and `dropped` in the single digits and `skipped=0`; G.711 with echo cancellation
as well. G.722 with echo cancellation is too slow on the ESP32-S3 (see
[Echo cancellation](echo-cancellation.md#in-a-call)): the board then sends only about 350 packets. The
sketch sets up the echo canceller as the TelephoneGUI example does (MDF with esp32-fft).

`tests/device/EchoMeasure` measures the echo of the board without a call: see
[Measuring the echo of a board](echo-cancellation.md#measuring-the-echo-of-a-board).

## Notes

- The phones and the device must reach each other: UDP 5060 (server), 5062 (device), 5071 and 5072
  (desktop phones), the RTP ports, and the mDNS group 224.0.0.251:5353. A firewall on the desktop
  blocks the calls from the device.
- WiFi power save delays packets by seconds. The telephone turns it off on the ESP32
  (`WiFi.setSleep(false)` in `Telephone::begin()`). A desktop on WiFi may have it on too
  (`iw dev <interface> get power_save`); the tests then need a longer `--ring-timeout`.
- Right after the device has joined the WiFi, the first packets can be held for a second or two
  (ARP), and the SIP retransmissions arrive together: the client ignores the repeated answers, and
  the server answers a repeated request with the answer it gave before.
- The unit tests in `tests/test_callback.cpp` run the same call-back scenarios in one process (with a
  server and direct), so a regression shows up without the network.
