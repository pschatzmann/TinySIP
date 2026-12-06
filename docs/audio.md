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

`SipMedia::loop()` does three things: it reads the packets that came, plays the ones whose time has come
(jitter buffer), and reads the microphone. It reads only the audio that has been in the microphone's
buffer for one frame (20 ms), at the pace of `millis()`: the `available()` of an I2S microphone does not
say what is in its buffer, and a read of more waits until the audio is there. A part that blocks lets the
packets that come meanwhile overflow the network's buffer. `media().worstTiming()` gives the longest time
of each part since the call started.

## Jitter buffer

The packets that come in wait in a jitter buffer (`SipJitterBuffer.h`) and are played at the pace of
the clock (`millis()`), in the order of their sequence numbers:

- Playing starts when two packets are in, or the first one has waited 40 ms.
- A packet that is missing at its turn is lost: the one before it is played once more at half the
  volume, then silence. One that comes after its turn is dropped; so is a duplicate.
- When the buffer runs empty (the other side paused), playing stops and starts again with the prefill.
- When more than three packets waited for a whole second, one is dropped, so the delay goes down
  again after the network was slow.
- It holds 16 packets of up to 60 ms (about 8 KB).

`client.media().jitterBuffer()` gives its counters: `lost()`, `late()` and `dropped()`.

## Echo cancellation

A board whose speaker is close to its microphone sends the far end's voice back to it. The echo
canceller (`SipEchoCanceller.h`) removes it from the microphone's audio before it is sent. It uses the
MDF canceller of arduino-audio-tools (`MDFEchoCancellation`, the algorithm of speexdsp), which learns
the echo while the call runs: what went to the speaker is its reference.

```cpp
client.media().setEchoCancellation(true);  // from the next call on; Telephone: setEchoCancellation()
```

- It covers an echo up to 128 ms late (`TINYSIP_ECHO_TAIL_MS`): the delay of the speaker's and the
  microphone's buffers and the room. On simulated echo it removes about 40 dB.
- It costs CPU time: on an ESP32-S3 at 240 MHz, 5.2 ms for each 20 ms of a G.711 call (about 26 % of a
  core) and 12.6 ms in a G.722 call (about 63 %). With the GUI on the same core a G.722 call with echo
  cancellation is close to the limit; a shorter `TINYSIP_ECHO_TAIL_MS` (64) needs about half.
- It works on blocks of 16 ms, so the microphone's audio is 16 ms later.
- It needs about 55 KB during a G.711 call and about 95 KB during a G.722 call, taken when the call
  starts and freed when it ends (on an ESP32 a board with PSRAM is the safe choice). When that memory
  is missing the call runs without it (a warning in the log).
- It is off by default; the telephone GUI has the setting **Echo cancel**. `TINYSIP_USE_ECHO_CANCELLATION`
  0 leaves it out of the build.
- Not done: residual echo suppression (what the filter leaves) and noise suppression.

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
