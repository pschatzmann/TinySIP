# Interoperability tests (Docker)

`tests/interop/run_interop.sh` runs TinySIP against real SIP software in a Docker image
(Debian with Kamailio and sipsak, `tests/interop/docker`), with `--network host`:

- sipsak against the TinySIP server: OPTIONS, REGISTER with digest, REGISTER with a wrong
  password (must fail), and a hand-written INVITE (`tests/interop/sip_invite.py`) to a
  registered TinySIP client, which must answer and receive the ACK
- two TinySIP clients through Kamailio: both register, alice calls bob, both connect

```sh
cmake --build build
tests/interop/run_interop.sh build      # logs go to /tmp/tinysip-interop/<time>/
```
