# Audio

```cpp
#include <TinySIP.h>   // with arduino-audio-tools installed
WiFiUDP rtpUdp;
client.setAudio(rtpUdp, microphone, speaker);  // 16 bit mono PCM, 8 kHz Stream / Print
```

## Requirements

Audio needs [arduino-audio-tools](https://github.com/pschatzmann/arduino-audio-tools) with its
G.711 codec ([codec-g7xx](https://github.com/pschatzmann/codec-g7xx)). The library detects it by the
header `AudioTools/AudioCodecs/CodecG7xx.h` and then defines `TINYSIP_HAS_AUDIOTOOLS`;
`TINYSIP_NO_AUDIOTOOLS` turns it off. Without audio-tools the client and the server still do the full
signalling, and the negotiated RTP address and codec are available from `client.remoteMedia()`.

The auto reply's recording also needs the Helix decoder of [codec-helix](https://github.com/pschatzmann/codec-helix)
(see below). On the desktop the CMake options are `AUDIOTOOLS_DIR`, `CODEC_G7XX_DIR` and `CODEC_HELIX_DIR`
(see [Desktop build](desktop-build.md)).

The media engine is a single G.711 stream without a jitter buffer. Packets are
decoded as they arrive, which is fine for a local network.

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
