# Echo cancellation

A board whose speaker is close to its microphone sends the far end's voice back to it. The echo
canceller removes it from the microphone's audio before it is sent. What went to the speaker is its
reference: it learns the echo while the call runs.

There is no default canceller: the sketch defines it and gives it to the phone. The examples
(TelephoneGUI, and the device tests) use the MDF canceller with the FFT of
[esp32-fft](https://github.com/pschatzmann/esp32-fft):

```cpp
#include <TinySIP.h>
#include <AudioTools/FFT/AudioESP32FFT.h>  // esp32-fft: the FFT of the echo canceller

audio_tools::AudioESP32FFT echoFFT;
SipEchoCanceller echoCanceller(echoFFT);

void setup() {
  telephone.setEchoCanceller(echoCanceller);  // SipClient: client.media().setEchoCanceller()
  ...
}
```

Then it is turned on and off with `telephone.setEchoCancellation(true)` (SipClient:
`client.media().setEchoCancellation(true)`), from the next call on. It is off by default; the telephone GUI has the
setting **Echo cancel**. Turned on without a canceller, the calls run without it (a warning in the log).
`TINYSIP_USE_ECHO_CANCELLATION` 0 leaves it out of the build. It needs arduino-audio-tools.

## How it works

- **The delay.** The echo comes late: the audio waits in the speaker's and the microphone's buffers.
  On the Hosyond ESP32-S3 board (TinySIP's I2S defaults: 6 DMA buffers of 128 frames, see
  [audio.md](audio.md#the-i2s-buffers)) a click comes back after 136 ms at 8 kHz and 86 ms at 16 kHz;
  with 6 buffers of 512 frames (the defaults of arduino-audio-tools) it was 426 ms and 194 ms. The
  canceller finds this delay during the call: once a second it compares the loudness of what was played
  and of the microphone (in steps of 4 ms, up to `TINYSIP_ECHO_MAX_DELAY_MS`, 600 ms) and gives the
  reference to the filter that much later (8 ms early: the filter starts a little before the echo).
- **The filter.** In `SipEchoCanceller` the MDF canceller of arduino-audio-tools
  (`MDFEchoCancellation`, the algorithm of speexdsp). It covers 128 ms after the delay
  (`TINYSIP_ECHO_TAIL_MS`): the room. It works on blocks of 16 ms, so the microphone's audio is 16 ms
  later.
- **Not done:** residual echo suppression (what the filter leaves) and noise suppression.

## What it removes and what it costs

On the Hosyond ESP32-S3 board at 240 MHz (`tests/device/EchoMeasure`: noise played loud on its own
speaker, the canceller run on the recording):

| | 8 kHz (G.711) | 16 kHz (G.722) |
|---|---|---|
| Real echo removed | 16.8 dB | 17.4 dB |
| CPU, MDF with esp32-fft (the examples) | 19 % of a core | 43 % |
| CPU, MDF with FFTReal | 22 % (28 % before the -O2 pragmas) | 52 % (64 % before) |
| Memory during a call | about 70 KB | about 115 KB |

- A simulated echo (the unit tests, `aec-test` of arduino-audio-tools) loses about 40 dB. The 17 dB of
  the real echo are what the filter can do with a small speaker: the rest is what the speaker adds that
  is not linear. It is weaker but still heard. A speaker that distorts (too loud) leaves more: turn the
  volume down when the canceller removes much less.
- The memory is taken when the call starts and freed when it ends (on an ESP32 a board with PSRAM is the
  safe choice). When it is missing the call runs without echo cancellation (a warning in the log).
- A shorter `TINYSIP_ECHO_TAIL_MS` (64) needs about half the CPU time and memory, for a board on a
  table.

## In a call

The audio runs in its own task on an ESP32 ([audio.md](audio.md#the-audio-task)), so the canceller
shares core 0 with the codec and the network. Calls of 10 s between the Hosyond board and a desktop
phone, through the WiFi (`tests/device/TelephoneSerialTest`):

| Call | The board | Audio task busy |
|---|---|---|
| G.711 | 0 to 1 lost, 0 to 8 dropped | 13 % |
| G.711 with echo cancellation | none lost, 2 dropped, nothing skipped (with FFTReal: 8 to 11 lost) | 46 % (with FFTReal: 57 %) |
| G.722 | none lost, 3 dropped | 45 % |
| G.722 with echo cancellation | falls behind: 30 % of the microphone's audio skipped, 350 of 500 packets sent (with FFTReal: 40 %) | 98 % |

G.711 with echo cancellation works. G.722 with echo cancellation still needs more than a core: the
canceller takes 43 %, the G.722 call itself 45 %, and with the network the audio task cannot keep up.
So while the canceller runs, the client offers and takes only G.711: `TINYSIP_G722_WITH_ECHO_CANCELLATION`
is 0 on a board (1 on the desktop), and `SipClient::setG722WithEchoCancellation(true)` allows G.722 again.
See [improvements.md](improvements.md).

## Choosing the echo canceller

The sketch defines the canceller and gives it to the phone (`setEchoCanceller()`); it is used from the
next call on, while echo cancellation is turned on.

### MDF

`SipEchoCanceller` takes the FFT of the sketch: any FFT driver of arduino-audio-tools that is right for
MDF ([below](#the-fft-of-the-mdf-canceller)). The examples use `AudioESP32FFT`; without esp32-fft:

```cpp
#include <AudioTools/FFT/AudioRealFFT.h>

audio_tools::AudioRealFFT echoFFT;  // FFTReal, part of arduino-audio-tools
SipEchoCanceller echoCanceller(echoFFT);
```

`setFFT()` changes it from the next call on; `fft()` gives the one in use.

### LMS

```cpp
#include <TinySIP.h>
#include <TinySIP/SipLMSEchoCanceller.h>

audio_tools::LMSEchoCancellationStream<int16_t> lms(Serial);  // the stream is not read
tinysip::SipLMSEchoCanceller<> aec(lms, 16);  // the LMS filter covers 16 ms after the delay

void setup() {
  ...
  lms.setMu(1e-10f);
  telephone.setEchoCanceller(aec);
  telephone.setEchoCancellation(true);
}
```

- `SipLMSEchoCanceller` takes an `LMSEchoCancellationStream` of arduino-audio-tools. The delay of the
  echo is still found by TinySIP, so the filter covers only the room after it. For each call it sets
  the filter's length to the tail at the call's sample rate (16 ms: 128 taps at 8 kHz, 256 at 16 kHz)
  and the filter's lag to 0.
- The step size (`setMu()`) is the sketch's choice. It is plain LMS on 16 bit samples, so the step must
  be tiny and depends on the loudness and the length: with 128 taps 3e-10 removed 42 dB of a simulated
  loud echo, 3e-11 learned too slowly (28 dB), and 1e-9 diverged (the echo came out 20 dB louder).
  1e-10 is a safe start. It has no protection against double talk.

### Any other

Derive from `SipEchoCancellerBase` (`begin()`, `end()`, `isActive()`, `played()`, `process()`), or
from `SipAlignedEchoCanceller` to keep TinySIP's delay finding and supply only the filter
(`cancelBlock()` and a few more).

### MDF or LMS

On the Hosyond board (`tests/device/EchoMeasure`, the same recording of noise):

| Canceller | 8 kHz removed, CPU | 16 kHz removed, CPU |
|---|---|---|
| MDF, 128 ms tail, esp32-fft (the examples) | 16.8 dB, 19 % | 17.4 dB, 43 % |
| LMS 16 ms, mu 1e-10 | 16.7 dB, 14 % | 17.2 dB, 52 % |
| LMS 16 ms, mu 3e-10 | 16.1 dB, 14 % | 15.6 dB, 52 % |
| LMS 32 ms, mu 1e-10 | 16.6 dB, 26 % | 16.5 dB, 102 % |

Both remove about as much of the real echo. LMS is a little cheaper at 8 kHz; at 16 kHz MDF with
esp32-fft is cheaper, and it covers 128 ms of the room instead of 16. The time of LMS grows with its
length and the rate, MDF's much less. (This is with the linear delay line of
`LMSEchoCancellationStream`; before, it copied its delay line out of a ring buffer for each sample and
took 71 % and 279 %.)

## The FFT of the MDF canceller

MDF does a forward and a reverse FFT of twice its block for each block: 256 values at 8 kHz, 512 at
16 kHz. Most of its time is in the FFT, so the FFT driver decides its CPU time.

The sketch chooses it. The examples use `AudioESP32FFT` of
[esp32-fft](https://github.com/pschatzmann/esp32-fft) (MIT), the fastest on an ESP32; it is plain C, so
the desktop build uses it as well (CMake: `ESP32_FFT_DIR`, or the folder next to TinySIP).

### The drivers compared

The FFT drivers of arduino-audio-tools ([FFT](https://github.com/pschatzmann/arduino-audio-tools/wiki/FFT))
with MDF on an ESP32-S3 at 240 MHz (`examples/tests/fft/fft-aec-benchmark` of arduino-audio-tools: a
128 ms tail and a synthetic echo, like the canceller in a call):

| FFT | CPU at 8 kHz | CPU at 16 kHz | Forward + reverse, 256 / 512 values | Echo removed (8 / 16 kHz) |
|---|---|---|---|---|
| ESP32FFT (esp32-fft) | 18.6 % | 41.7 % | 279 / 574 µs | 41.8 / 41.5 dB |
| RealFFT (FFTReal) | 21.9 % | 51.5 % | 341 / 722 µs | 41.8 / 41.5 dB |
| EspressifFFT (esp-dsp) | 22.2 % | 50.6 % | 370 / 757 µs | 41.8 / 41.5 dB |
| KissFFT (16 bit integers) | 47.3 % | 105 % | 1282 / 2729 µs | 21.7 / 13.7 dB |
| FixedFFT (fixedpoint-fft) | 36 % (float) to 115 % (int32) | 82 % to 256 % | | 0.6 / 0.1 dB |

ESP32FFT is the fastest; it takes 4 KB (8 kHz) to 9 KB (16 kHz) more internal RAM than FFTReal for its
tables. What came out of the comparison:

- **The drivers had to be right for MDF first.** MDF expects the convention of FFTReal: the bins
  0..N/2 of e^-i, and a reverse FFT from those bins that gives N x the signal. `FFTDriverESP32FFT` did
  not unpack the format of esp32-fft (DC and Nyquist in the first two values) and did not begin again
  for a new size; `FFTDriverEspressifFFT` gave a wrong spectrum (its bit reversal for a real FFT) and
  could not initialize the tables of esp-dsp again after they had been freed: it is now a real FFT of N
  made from a complex FFT of N/2. `FFTDriverKissFFT` kept the imaginary part of the last transform in
  its input, did not mirror the bins for the reverse FFT, freed its reverse plan twice (a heap
  corruption) and did not scale its integers: it now scales each block into the range of its numbers.
  These fixes are in arduino-audio-tools.
- **KissFFT is built with 16 bit integers** on Arduino (`FIXED_POINT` in `kiss_arduino_config.h` of
  kissfft). That limits what MDF removes to 22 dB at 8 kHz and 14 dB at 16 kHz, and it is the slowest;
  with float (or 32 bit integers) it removes as much as the others.
- **FixedFFT** ([fixedpoint-fft](https://github.com/pschatzmann/fixedpoint-fft)) does not work with
  MDF, and is slower than the float drivers even with integers: the ESP32-S3 has a fast FPU.
- **The optimization level matters.** The ESP32 core of Arduino builds with `-Os`. `-O2` makes the
  FFT and MDF 18 to 20 % faster (`-O3` is no faster than `-O2`). The FFT drivers, FFTReal and MDF of
  arduino-audio-tools and `fft.c` of esp32-fft therefore compile with
  `#pragma GCC optimize("O2")`; the numbers above are with it (without: ESP32FFT 22.0 / 47.9 %, RealFFT
  26.8 / 61.2 %, EspressifFFT 30.3 / 65.7 %). `AUDIOTOOLS_NO_O2` and `ESP32_FFT_NO_O2` keep the
  optimization of the build.

## Measuring the echo of a board

`tests/device/EchoMeasure` measures the echo of a board and suggests the settings. It sends nothing
over the network. It uses the audio of the board of its header (`board.speaker()`) (the Hosyond board; change the
include for another one). It needs PSRAM.

```sh
arduino-cli compile --upload -p /dev/ttyACM0 -b <fqbn> tests/device/EchoMeasure
arduino-cli monitor -p /dev/ttyACM0 -c baudrate=115200
```

Put the board where it is used and keep the room quiet; the speaker is loud. For 8 kHz and 16 kHz it
plays a click every 500 ms and records the microphone, paced like a call; then it plays noise for 8 s
and runs the echo canceller on the recording. The Hosyond board with the defaults:

```
RESULT 8000 Hz clicks: the room 19 rms; the loudest after each click: 136 ms (2365)  136 ms (2366)  ...
RESULT 8000 Hz canceller: the echo 3299 rms, 475 rms left: 16.8 dB removed (27.6 dB above the room); delay found: 128 ms; CPU 19 % of a core
RESULT 8000 Hz LMS 16 ms, mu 1e-10: 480 rms left: 16.7 dB removed; delay found: 128 ms; CPU 14 % of a core
...
RESULT 16000 Hz clicks: the room 33 rms; the loudest after each click: 86 ms (3516)  86 ms (3663)  ...
RESULT 16000 Hz canceller: the echo 7404 rms, 998 rms left: 17.4 dB removed (29.3 dB above the room); delay found: 80 ms; CPU 43 % of a core
RESULT 16000 Hz LMS 16 ms, mu 1e-10: 1023 rms left: 17.2 dB removed; delay found: 80 ms; CPU 52 % of a core
...
RESULT the settings: I2S_BUFFER_COUNT 6, I2S_BUFFER_SIZE 128, TINYSIP_ECHO_TAIL_MS 128, TINYSIP_ECHO_MAX_DELAY_MS 600, the canceller's FFT esp32-fft
RESULT suggestion: the echo comes after up to 136 ms: TINYSIP_ECHO_MAX_DELAY_MS 600 is enough (300 would do; less is less CPU time once a second)
```

How to read it:

- **Clicks**: the delay of the echo after each click and its level in brackets. The delays should be
  the same; a level near the room's means the echo was not heard (the speaker is off or too quiet).
- **Canceller**: how much of the echo it removed in the last 2 s (after it learned), the delay it found
  (8 ms before the clicks' delay: the filter starts a little early) and its CPU time. The **LMS**
  lines are the same for `SipLMSEchoCanceller` with the settings in `kLms` of the sketch. "delay found:
  none" means the echo did not match what was played clearly enough.

## The settings

Before `#include <TinySIP.h>`, or as build flags:

| Define | Default | Set it to |
|---|---|---|
| `TINYSIP_USE_ECHO_CANCELLATION` | 1 with arduino-audio-tools | 0 leaves the canceller out of the build |
| `TINYSIP_ECHO_MAX_DELAY_MS` | 600 | more than the clicks' delay, with room for a slower audio in a call: about 1.5 x the delay + 50 ms. Larger costs a little CPU once a second and 4 bytes of memory per 4 ms |
| `TINYSIP_ECHO_TAIL_MS` | 128 | the length of the echo after its delay (the room). 128 ms covers a small room; 64 halves the CPU time and memory, for a board on a table |
| `I2S_BUFFER_COUNT`, `I2S_BUFFER_SIZE` | 6, 128 | as small as the pauses of the audio allow ([audio.md](audio.md#the-i2s-buffers)). They change the echo's delay: measure again |

The dB removed hardly depend on these: about 17 dB is what the filter can do with a small speaker.

## Tests

- Unit tests (`tests/test_media.cpp`): MDF and LMS on a simulated echo at 8 and 16 kHz and at the
  delays of the board, the delay found, the FFT over several calls, and a call without a canceller.
- `tests/device/EchoMeasure`: the real echo of a board (above).
- `tests/device/TelephoneSerialTest`: calls with echo cancellation ([device-tests.md](device-tests.md)).
- arduino-audio-tools: `examples/tests/aec/aec-test` (MDF and LMS on a synthetic echo, PASS or FAIL)
  and `examples/tests/fft/fft-aec-benchmark` (the FFT drivers with MDF, the table above).
