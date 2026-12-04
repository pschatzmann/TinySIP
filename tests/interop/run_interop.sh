#!/usr/bin/env bash
# Interoperability tests against real SIP software in Docker.
#
#   A. third-party messages (sipsak, a hand-written INVITE) against the
#      TinySIP server, with a TinySIP client as the callee
#   B. two TinySIP clients through a Kamailio proxy/registrar
#
# Requires: docker, and a CMake build with the examples and tests
# (cmake --build build). Usage: tests/interop/run_interop.sh [build-dir]
# Logs are written to a fresh directory under $OUT (default /tmp/tinysip-interop).

set -u

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD="${1:-$ROOT/build}"
IMAGE=tinysip-kamailio:latest
KAM_NAME=tinysip-interop-kamailio
OUT="${OUT:-/tmp/tinysip-interop}/$(date +%Y%m%d-%H%M%S)"
mkdir -p "$OUT"

PASS=0
FAIL=0
PIDS=()

check() {  # check <name> <0|1 exit status>
  if [ "$2" -eq 0 ]; then
    echo "PASS  $1"
    PASS=$((PASS + 1))
  else
    echo "FAIL  $1"
    FAIL=$((FAIL + 1))
  fi
}

cleanup() {
  for p in "${PIDS[@]}"; do kill "$p" 2>/dev/null; done
  docker rm -f "$KAM_NAME" >/dev/null 2>&1
}
trap cleanup EXIT

for bin in examples/SipServer examples/SipClient \
           tests/tinysip_interop_kamailio_bob tests/tinysip_interop_kamailio_alice; do
  if [ ! -x "$BUILD/$bin" ]; then
    echo "missing $BUILD/$bin (run cmake --build $BUILD)"
    exit 2
  fi
done
if ! command -v docker >/dev/null; then
  echo "docker is required"
  exit 2
fi

echo "building $IMAGE"
docker build -q -t "$IMAGE" "$ROOT/tests/interop/docker" >"$OUT/docker-build.log" 2>&1
check "docker image builds" $?

sipsak() {
  docker run --rm --network host --entrypoint sipsak "$IMAGE" "$@"
}

echo "== A. sipsak and raw INVITE against the TinySIP server"
timeout 60 "$BUILD/examples/SipServer" >"$OUT/a-server.log" 2>&1 &
PIDS+=($!)
sleep 1
# bob: the SipClient of the examples, with bob's account (the defaults of the sketch are alice's)
timeout 50 env TINYSIP_USER=bob TINYSIP_PASSWORD=bob-secret TINYSIP_LOCAL_PORT=5062 \
  TINYSIP_SIP_SERVER=127.0.0.1 "$BUILD/examples/SipClient" >"$OUT/a-bob.log" 2>&1 &
PIDS+=($!)
sleep 3

sipsak -vv -s sip:127.0.0.1:5060 >"$OUT/a-options.log" 2>&1
grep -q "SIP/2.0 200 OK" "$OUT/a-options.log"
check "OPTIONS answered with 200 OK (sipsak)" $?

sipsak -vv -U -u alice -a alice-secret -s sip:alice@127.0.0.1:5060 >"$OUT/a-register.log" 2>&1
grep -q "OK" "$OUT/a-register.log" && ! grep -q "error" "$OUT/a-register.log"
check "REGISTER with digest authentication (sipsak)" $?

sipsak -vv -U -u alice -a wrong-password -s sip:alice@127.0.0.1:5060 >"$OUT/a-register-bad.log" 2>&1
grep -q "error" "$OUT/a-register-bad.log"
check "REGISTER with wrong password is rejected (sipsak)" $?

python3 -I "$ROOT/tests/interop/sip_invite.py" 127.0.0.1 5060 bob 127.0.0.1 \
  >"$OUT/a-invite.log" 2>&1
check "INVITE to registered bob is answered and ACKed" $?
sleep 1
grep -q "call connected" "$OUT/a-bob.log"
check "bob client reports the call connected" $?

echo "== B. two TinySIP clients through Kamailio"
docker rm -f "$KAM_NAME" >/dev/null 2>&1
docker run -d --name "$KAM_NAME" --network host "$IMAGE" >"$OUT/b-kamailio-id.log" 2>&1
sleep 2
timeout 40 "$BUILD/tests/tinysip_interop_kamailio_bob" >"$OUT/b-bob.log" 2>&1 &
PIDS+=($!)
sleep 2
timeout 40 "$BUILD/tests/tinysip_interop_kamailio_alice" >"$OUT/b-alice.log" 2>&1 &
PIDS+=($!)
wait "${PIDS[@]: -2}" 2>/dev/null
docker logs "$KAM_NAME" >"$OUT/b-kamailio.log" 2>&1

grep -q "registered" "$OUT/b-bob.log" && grep -q "registered" "$OUT/b-alice.log"
check "bob and alice register at Kamailio" $?
grep -q "call connected" "$OUT/b-bob.log"
check "bob side: call connected via Kamailio" $?
grep -q "call connected" "$OUT/b-alice.log"
check "alice side: call connected via Kamailio" $?

echo
echo "passed $PASS, failed $FAIL. Logs: $OUT"
[ "$FAIL" -eq 0 ]
