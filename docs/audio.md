# Audio

```cpp
#include <TinySIP.h>   // with arduino-audio-tools installed
WiFiUDP rtpUdp;
client.setAudio(rtpUdp, microphone, speaker);  // 16 bit mono PCM, 8 kHz Stream / Print
```

## Requirements

Audio needs [arduino-audio-tools](https://github.com/pschatzmann/arduino-audio-tools) with its
G.711 codec ([codec-g7xx](https://github.com/pschatzmann/codec-g7xx)). The library detects it by the
header `AudioTools/AudioCodecs/CodecG7xx.h`. 
`TINYSIP_USE_AUDIOTOOLS` 0 turns it off. Without audio-tools the client and the server still do the full
signalling, and the negotiated RTP address and codec are available from `client.remoteMedia()`.

The auto reply's recording also needs the Helix decoder of [codec-helix](https://github.com/pschatzmann/codec-helix)
(see below). On the desktop the CMake options are `AUDIOTOOLS_DIR`, `CODEC_G7XX_DIR` and `CODEC_HELIX_DIR`
(see [Desktop build](desktop-build.md)).

The media engine is a single G.711 or G.722 stream with a jitter buffer and an optional echo
canceller.

## Timing

The audio of a call does three things: it reads the packets that came, plays the ones whose time has come
(jitter buffer), and reads the microphone. It reads only the audio that has been in the microphone's
buffer for one frame (20 ms), at the pace of `millis()`: the `available()` of an I2S microphone does not
say what is in its buffer, and a read of more waits until the audio is there. A part that blocks lets the
packets that come meanwhile overflow the network's buffer. `media().worstTiming()` gives the longest time
of each part since the call started.

### The audio task

On an ESP32 this runs in its own task (the `Task` of arduino-audio-tools, a FreeRTOS task), started with
the first call: once a millisecond during a call, and a pause of 20 ms between calls. It does not
wait for the sketch's `loop()`, where a full redraw of the screen takes up to 225 ms; then the small I2S
buffers (below) do not run dry. `SipMedia::loop()` (called by `SipClient::loop()`) does nothing then.
A lock keeps the start and the end of a call (from `loop()`) apart from the audio task.

| Define | Default | |
|---|---|---|
| `TINYSIP_USE_AUDIO_TASK` | 1 on an ESP32 | 0: the audio runs in `loop()`; elsewhere it always does |
| `TINYSIP_AUDIO_TASK_STACK` | 8192 | the task's stack in bytes |
| `TINYSIP_AUDIO_TASK_PRIORITY` | 3 | above `loop()` (1), below WiFi |
| `TINYSIP_AUDIO_TASK_CORE` | 0 | the sketch's `loop()` and the screen run on core 1 |

`media().isInTask()` says whether the audio runs in the task, `media().taskStackFree()` the stack it
never used (about 5.6 KB of the 8 KB), `media().samplesSkipped()` the microphone's audio that was
skipped because the task fell behind, and `media().worstTiming().busyUs` the time the task worked
during the call.

Calls of 10 s between the Hosyond ESP32-S3 board and a desktop phone, through the WiFi:

| Call | Without the task (in `loop()`) | In the task (core 0) |
|---|---|---|
| G.722 | 3 to 5 packets lost, 12 to 32 dropped (screen redraws) | none lost, 0 to 6 dropped, task busy 41 % |
| G.711 | 1 lost, 5 dropped | 0 to 1 lost, 0 to 8 dropped, task busy 13 % |
| G.711 with echo cancellation | | none lost, 2 dropped, task busy 46 % |
| G.722 with echo cancellation | 24 lost, 81 dropped | the task falls behind: 30 % of the microphone's audio is skipped |

(The echo cancellation with MDF and the FFT of esp32-fft, see [Echo cancellation](echo-cancellation.md#in-a-call).)
G.722 with echo cancellation needs more than a core of an ESP32-S3 (the canceller alone 43 %, the
G.722 call 45 %): use G.711 when echo cancellation is on. On
core 1 at a higher priority the task keeps up, but the sketch's `loop()` then waits for seconds; at
the priority of `loop()` (1) the two take turns and the task falls behind as well.

## Jitter buffer

The packets that come in wait in a jitter buffer (`SipJitterBuffer.h`) and are played at the pace of
the clock (`millis()`), in the order of their sequence numbers:

- Playing starts when two packets are in, or the first one has waited 40 ms.
- A packet that is missing at its turn is lost: the one before it is played once more at half the
  volume, then silence. One that comes after its turn is dropped; so is a duplicate.
- When the buffer runs empty (the other side paused), playing stops and starts again with the prefill.
- When more than three packets waited for a whole second, one is dropped, so the delay goes down
  again after the network was slow.
- At most 40 ms are played at once. When the audio was not served for longer (without the audio
  task: a full redraw of the screen in `loop()`), the speaker played silence meanwhile: the packets
  of that time are dropped. Writing them all would block, because the speaker's I2S buffer is small
  (see below).
- It holds 16 packets of up to 60 ms (about 8 KB).

`client.media().jitterBuffer()` gives its counters: `lost()`, `late()` and `dropped()`.

## Echo cancellation

A board whose speaker is close to its microphone sends the far end's voice back to it: the echo
canceller removes it from the microphone's audio before it is sent.

```cpp
audio_tools::AudioESP32FFT echoFFT;       // #include <AudioTools/FFT/AudioESP32FFT.h> (esp32-fft)
SipEchoCanceller echoCanceller(echoFFT);  // MDF, as in the TelephoneGUI example
...
telephone.setEchoCanceller(echoCanceller);  // there is no default canceller
telephone.setEchoCancellation(true);        // from the next call on
```

How it works, what it removes (about 17 dB of the real echo of the Hosyond board) and costs (19 % of a
core of an ESP32-S3 at 8 kHz, 43 % at 16 kHz), how to choose the canceller (MDF or LMS) and its FFT,
and how to measure the echo of a board: [echo-cancellation.md](echo-cancellation.md).

## The I2S buffers

During a call the speaker's I2S buffer is full: its size is the delay of what is heard, and it is part
of the echo's delay. The defaults are in `SipConfig.h`, with the names of arduino-audio-tools:

| Define | Default | |
|---|---|---|
| `I2S_BUFFER_COUNT` | 6 | DMA buffers for each direction |
| `I2S_BUFFER_SIZE` | 128 | frames in each buffer: 6 x 128 are 96 ms at 8 kHz, 48 ms at 16 kHz |

They apply to each I2S stream of the sketch when `TinySIP.h` is included before `AudioTools.h` (or
define them before both). The board's header uses them (`cfg.buffer_count`, `cfg.buffer_size`).
Smaller is less delay; but the buffer must outlast the longest pause of the audio (in the audio task:
a few milliseconds; without it: the longest `loop()`), or the speaker runs dry (the jitter buffer then
drops what was due meanwhile, so the delay stays the same).

## G.722 (wideband)

G.722 sends 16 kHz audio (speech up to 7 kHz) at the 64 kbit/s of G.711. It needs
[codec-g722](https://github.com/pschatzmann/codec-g722) and is off by default; turn it on before
the include:

```cpp
#define TINYSIP_USE_G722 1   // the TelephoneGUI example does this
#include <TinySIP.h>
```

With it the client offers `RTP/AVP 9 0 8`: G.722 first, then PCMU and PCMA. A call uses G.722 when
both sides have it, otherwise G.711, so a phone with G.722 still calls one without it.
`client.setG722(false)` turns it off at run time; `client.isG722()` says whether it is on.
As RFC 3551 requires, the SDP names it `G722/8000` and the RTP timestamp counts 8000 per second,
although the audio is 16 kHz: a 20 ms packet holds 320 samples in 160 bytes.

The microphone and the speaker must then run at 16 kHz. `client.onAudioFormat(cb)` reports the rate
before the media starts (16000 for G.722, 8000 for G.711) and 8000 when the call ends, so a sketch can
set its audio streams:

```cpp
client.onAudioFormat([](int rate) {
  AudioInfo info(rate, 1, 16);
  mic.setAudioInfo(info);
  speaker.setAudioInfo(info);
});
```

`Telephone` (and so the telephone GUI) does this itself. The server forwards the SDP of a call between
phones unchanged; its auto reply takes G.711 only. On the desktop the CMake option is
`CODEC_G722_DIR`; when codec-g722 is found next to TinySIP the build turns G.722 on.

## DTMF and the auto reply

`SipDtmf.h` finds the touch tones in the decoded audio. It uses one Goertzel filter of
arduino-audio-tools per DTMF frequency (697 to 1633 Hz), decides every 25.6 ms block, and
reports a key when the same key is seen in two blocks in a row, with silence or another
key before it. The server's auto reply (see [Tutorial](tutorial.md)) uses it for the
extension of a caller. Only in-band tones are detected; RFC 2833 key events are not.

`SipIvr.h` is the media of that call: it plays the recording on leg A, decodes the caller's
audio for keys, and relays the RTP packets of both legs once the user answers.

## Recording files (Helix decoder)

The recording of the auto reply is loaded with the Helix decoder of arduino-audio-tools
(`DecoderHelix`, from [codec-helix](https://github.com/pschatzmann/codec-helix)). It reads WAV,
MP3 and AAC files. The decoded audio is converted to mono with `ChannelFormatConverterStream` and
to 8 kHz with `ResampleStream`, the format the server plays as G.711. `SipRecording.h` holds this
conversion: `SipRecording::decode(data, len, pcm, error)`.

The desktop build finds codec-helix through `CODEC_HELIX_DIR`. Without it (or without
arduino-audio-tools) recordings cannot be decoded, and the Settings page says so.
