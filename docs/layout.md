# Layout

```
src/TinySIP.h            umbrella header
src/TinySIP/gui/GUI.h    umbrella header for GUI code (TelephoneGUI + SipServerGUI)
src/tinysip/
  SipConfig.h            limits and timers
  SipUtil.h              random values, parameter parsing
  SipMD5.h               MD5 for digest authentication
  SipUri.h               sip: URIs
  SipMessage.h           request / response parse, serialize, headers
  SipDigest.h            RFC 2617 digest
  SipSdp.h               SDP offer / answer (G.711)
  SipRtp.h               RTP header, SipMedia (AudioTools, optional)
  SipDirectory.h         the user directory document: read and write with TinyJSON
  SipTransport.h         UDP send / receive
  SipTransaction.h       client and server transaction table
  SipDialog.h            call state
  SipLogger.h            the SIP log: levels and output (Serial by default)
  SipLogBuffer.h         the last log lines, for the Log pages of the GUIs
  client/                the user agent and the telephone
    SipClient.h          user agent
    SipPhones.h          discovery of the phones (mDNS, optional)
    SipContacts.h        the contact list
    Telephone.h          the telephone without a screen: client, settings, contacts, messages, discovery, files, ringtone
  server/                the SIP server and its audio features
    SipServer.h          registrar and proxy
    SipIvr.h             auto reply media: recording, key input and audio relay (AudioTools, optional)
    SipDtmf.h            DTMF key detection, Goertzel filters of AudioTools (optional)
    SipRecording.h       decodes the recording file (WAV, MP3, AAC) with the Helix decoder (optional)
    SipServerFiles.h     the server's settings, accounts, registrations and messages in a SipStorage
  storage/               where the files are kept (see storage.md)
    SipStorage.h         SipStorage, SipFile, SipFSStorage (any Arduino FS)
    SipSDMMCStorage.h    the SD card on the SD_MMC pins
    SipSDStorage.h       an SD card on SPI
    SipSMBStorage.h      a Windows share (TinySMB)
    SipFTPStorage.h      a FTP server (TinyFTP)
  guiclient/             the telephone screens (TinyMaterialDesign, optional)
    TelephoneGUI.h       phone screen
    TelephoneContext.h, TelephoneWidgets.h, SipTheme.h, *Page.h, *Dialog.h, ContactMenu.h
  guiserver/             the server status screen (TinyMaterialDesign, optional)
    SipServerGUI.h       server status screen
    AddUserDialog.h      the Add user dialog of the server screen
  boards/                one class per board: display, audio (speaker(), microphone()) and SD pins (configure())
examples/                Arduino sketches (SipServer, SipClient, TelephoneGUI, SipServerGUI), built for boards and the desktop
tests/                   unit, loopback, media and interop tests
docs/                    tutorial and reference pages (presence.md, user-directory.md: SUBSCRIBE / NOTIFY)
```
