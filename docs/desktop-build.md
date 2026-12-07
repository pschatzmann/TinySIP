# Desktop build (CMake + Arduino-Emulator)

```sh
export ARDUINO_LIBRARIES_DIR=/path/to/Arduino/libraries
cd "$ARDUINO_LIBRARIES_DIR/TinySIP"
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

When TinySIP and its Arduino-library dependencies are installed as sibling
folders in the Arduino libraries directory, CMake finds them automatically.
TinyJSON is required (`TINYJSON_DIR`), and with arduino-audio-tools also esp32-fft
(`ESP32_FFT_DIR`: the FFT of the echo canceller in the sketches): without them the
configure stops with an error.
`Arduino-Emulator` is separate: set `ARDUINO_EMULATOR_DIR` if you keep a local
clone, otherwise it is fetched automatically.

Options: `TINYSIP_BUILD_TESTS`, `TINYSIP_BUILD_EXAMPLES`, `TINYSIP_ARDUINO_EMULATOR`,
`TINYSIP_AUDIOTOOLS`. Without arduino-audio-tools the library still does full
signalling; the negotiated RTP address and codec are available from
`client.remoteMedia()`.

The tests run a registrar, a proxy and several clients on the loopback interface. They cover:

- registration, with and without digest authentication, and unregister;
- calls: answer, hang up, CANCEL while ringing, 404 for an unknown user;
- blind transfer during a call;
- presence and the user directory, including the numbers the server assigns;
- the trunk: the outbound digest challenge, and calls in from the trunk with extensions and the receptionist;
- OPTIONS to the server itself (200 OK);
- with audio-tools: a G.711 round trip of a tone over RTP, and the auto reply collecting DTMF keys.

The screenshot targets (`tinysip_*_screenshot`) render the GUIs to BMP files; see
[Telephone GUI](telephone-gui.md) and [Server status GUI](server-gui.md).

Every example is an Arduino sketch in `examples/` and also builds on the desktop
(`build/examples/tinysip_example_*`):

```sh
build/examples/tinysip_example_server    # registrar + proxy on 127.0.0.1:5060
build/examples/tinysip_example_bob       # bob: answers calls
build/examples/tinysip_example_alice     # alice: registers and calls bob
```
