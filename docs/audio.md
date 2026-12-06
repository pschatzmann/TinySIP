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

The media engine is a single G.711 or G.722 stream without a jitter buffer. Packets are
decoded as they arrive, which is fine for a local network.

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
