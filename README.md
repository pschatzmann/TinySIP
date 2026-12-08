# TinySIP

[![Arduino Library](https://img.shields.io/badge/Arduino-Library-blue.svg)](https://www.arduino.cc/reference/en/libraries/)
[![Build: CMake](https://img.shields.io/badge/Build-CMake-064F8C.svg?logo=cmake)](CMakeLists.txt)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

There are many powerful, inexpensive boards with a display, microphones and an audio output. They are the perfect platform for a SIP telephone or a SIP server with a status screen, and TinySIP runs on them as it runs on the desktop.

TinySIP was developed for [TinyOS](https://github.com/pschatzmann/TinyOS), a small app system for touch displays, but it can also be used stand alone: the SIP client and server need only [TinyMDNS](https://github.com/pschatzmann/TinyMDNS), and the GUI screens are optional.

This project provides a header-only SIP (RFC 3261) **client** and **server** for Arduino. The same code
builds for boards (ESP32, RP2040, ...) and on the desktop through
[Arduino-Emulator](https://github.com/pschatzmann/Arduino-Emulator) with CMake.

- `SipClient`: user agent with digest-authenticated REGISTER, calls (INVITE, 180, 200,
  ACK, BYE, CANCEL), answer and reject, and G.711 audio negotiation (PCMU / PCMA).
- `SipServer`: registrar and stateful proxy that routes calls between registered users.
- Presence: a client subscribes to another user and is told when it comes online or goes offline.
- User directory: a client subscribes to the list of accounts, with their numbers and online state,
  and is told about every change ([User directory](docs/user-directory.md)).
- Calls from outside: a trunk to a provider, extensions after the trunk number, a receptionist, and
  an auto reply that plays a recording and lets the caller enter the extension.
- Blind transfer of a call to another number (REFER).
- Accounts can be created by the phones themselves (self-registration) or stored as JSON.
- `SipMedia` (optional): G.711 audio over RTP via
  [arduino-audio-tools](https://github.com/pschatzmann/arduino-audio-tools).
- `TelephoneGUI` (optional): a phone screen with contacts, settings, transfer and a log page, via
  [TinyMaterialDesign](https://github.com/pschatzmann/TinyMaterialDesign).
- `SipServerGUI` (optional): a status screen for the server (registered users, trunk and auto reply
  settings, log), also via TinyMaterialDesign.
- Accounts and registrations are stored as JSON documents with
  [TinyJSON](https://github.com/pschatzmann/TinyJSON).

Include `TinySIP.h` and nothing else.

## Documentation

- [Tutorial: what SIP is and how a call flows](docs/tutorial.md)
- [Quick start](docs/quick-start.md)
- [Desktop build and tests](docs/desktop-build.md)
- [Telephone GUI](docs/telephone-gui.md)
- [mDNS discovery](docs/mdns-discovery.md)
- [Server status GUI](docs/server-gui.md)
- [JSON storage (TinyJSON)](docs/json-storage.md)
- [Storage of the files (SD_MMC, SD, SMB, FTP)](docs/storage.md)
- [Presence (SUBSCRIBE and NOTIFY)](docs/presence.md)
- [Text messages (MESSAGE)](docs/text-messages.md)
- [Text messages on the telephone screen](docs/text-messages-gui.md)
- [User directory](docs/user-directory.md)
- [Audio](docs/audio.md)
- [Echo cancellation](docs/echo-cancellation.md)
- [Interoperability tests (Docker)](docs/interop-tests.md)
- [Call tests on the network and on the device](docs/device-tests.md)
- [Configuration](docs/configuration.md)
- [Scope and limits](docs/scope-and-limits.md)
- [Potential improvements](docs/improvements.md)
- [Layout](docs/layout.md)
- [Class Documentation](https://pschatzmann.github.io/TinySIP/annotated.html)

## Installation in Arduino

You can download the library as zip and call include Library -> zip library. Or you can git clone this project into the Arduino libraries folder e.g. with

```
cd  ~/Documents/Arduino/libraries
git clone https://github.com/pschatzmann/TinySIP.git
```

I recommend to use git because you can easily update to the latest version just by executing the ```git pull``` command in the project folder.

The examples are under File -> Examples -> TinySIP.

### Dependencies

Required (the client and the server both use them, on the boards and on the desktop):

- [TinyMDNS](https://github.com/pschatzmann/TinyMDNS): the server advertises itself and the phones find the server and each other.
- [TinyJSON](https://github.com/pschatzmann/TinyJSON): the JSON documents of the server (accounts, registrations, settings and messages), the user directory and the telephone's settings, see [JSON storage](docs/json-storage.md).

Optional, each only for its own feature:

- [arduino-audio-tools](https://github.com/pschatzmann/arduino-audio-tools): RTP audio, see [Audio](docs/audio.md). Without it the signalling works, but there is no media.
- [codec-g7xx](https://github.com/pschatzmann/codec-g7xx): the G.711 codec (PCMU / PCMA) that arduino-audio-tools uses for RTP.
- [codec-g722](https://github.com/pschatzmann/codec-g722): the G.722 wideband codec (16 kHz), used when `TINYSIP_USE_G722` is 1, see [Audio](docs/audio.md#g722-wideband).
- [esp32-fft](https://github.com/pschatzmann/esp32-fft): the FFT of the echo canceller in the TelephoneGUI example (`AudioESP32FFT`), see [Echo cancellation](docs/echo-cancellation.md). The desktop build needs it.
- [codec-helix](https://github.com/pschatzmann/codec-helix): decodes the WAV, MP3 and AAC recordings of the auto reply. Without it the recordings cannot be decoded.
- [TinyMaterialDesign](https://github.com/pschatzmann/TinyMaterialDesign): the `TelephoneGUI` and `SipServerGUI` screens, see [Telephone GUI](docs/telephone-gui.md) and [Server status GUI](docs/server-gui.md).
- [TinySMB](https://github.com/pschatzmann/TinySMB) and [TinyFTP](https://github.com/pschatzmann/TinyFTP): optional, to keep the files on a Windows share (`SipSMBStorage`) or a FTP server (`SipFTPStorage`), see [Storage of the files](docs/storage.md).
- [TinyGPU](https://github.com/pschatzmann/TinyGPU): the display and touch drivers of the boards, used by TinyMaterialDesign.
- [TinyFonts](https://github.com/pschatzmann/TinyFonts): the fonts of the GUI screens.

Desktop build only (see [Desktop build and tests](docs/desktop-build.md)):

- [Arduino-Emulator](https://github.com/pschatzmann/Arduino-Emulator): the Arduino API on the desktop. CMake fetches it when no local clone is given.
- [SDL2](https://www.libsdl.org/): the window of the GUI examples on the desktop.
- [CMake](https://cmake.org/) to configure the build.

To build and run on the desktop instead, see [Desktop build and tests](docs/desktop-build.md).

## License

TinySIP is released under the MIT license (see [LICENSE](LICENSE)). Its dependencies have their own licenses:

- [TinyMDNS](https://github.com/pschatzmann/TinyMDNS) (required): MIT.
- [TinyJSON](https://github.com/pschatzmann/TinyJSON) (required): MIT.
- [arduino-audio-tools](https://github.com/pschatzmann/arduino-audio-tools) (optional, RTP audio): **GPL v3**. A sketch or program that uses it is distributed under the GPL.
- [codec-g722](https://github.com/pschatzmann/codec-g722) (optional, G.722): Carnegie Mellon University code, free for any use (acknowledgement appreciated), with public domain contributions by Steve Underwood.
- [esp32-fft](https://github.com/pschatzmann/esp32-fft) (optional, the FFT of the echo canceller): MIT.
- [codec-helix](https://github.com/pschatzmann/codec-helix) (optional, recordings): the decoder is under the RealNetworks Public Source License. AAC decoding may need its own license.
- [codec-g7xx](https://github.com/pschatzmann/codec-g7xx) (optional, G.711): Sun Microsystems source code, free for unrestricted use with acknowledgement.
- [TinyMaterialDesign](https://github.com/pschatzmann/TinyMaterialDesign), [TinyGPU](https://github.com/pschatzmann/TinyGPU), [TinyFonts](https://github.com/pschatzmann/TinyFonts) (optional, GUI): Apache 2.0. The fonts generated by TinyFonts have their own licenses, see its wiki.
- [Arduino-Emulator](https://github.com/pschatzmann/Arduino-Emulator) (desktop build): LGPL v2.1.

