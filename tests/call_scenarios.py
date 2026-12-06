#!/usr/bin/env python3
"""Call scenarios over the real network: phones call each other, the callee rejects (or the caller
gives up, or the call is answered and ended), and then the callee calls back. Each call must ring at
the callee AND the caller must see it ringing.

The phones are desktop phone agents (build/tests/tinysip_phone_agent) and optionally the ESP32-S3
running tests/device/TelephoneSerialTest (on a serial port). With --server the desktop SipServer
example is started; without it the phones call each other directly.

  python3 tests/call_scenarios.py --server                     # two desktop phones through the server
  python3 tests/call_scenarios.py                              # two desktop phones, direct calls
  python3 tests/call_scenarios.py --server --device /dev/ttyACM0
  python3 tests/call_scenarios.py --device /dev/ttyACM0 --rounds 10

Exit code 0 when every scenario passed.
"""

import argparse
import os
import queue
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, "build")
AGENT = os.path.join(BUILD, "tests", "tinysip_phone_agent")
SERVER = os.path.join(BUILD, "examples", "SipServer")

ACCOUNTS = {"alice": "alice-secret", "bob": "bob-secret", "carol": "carol-secret", "esp": "esp-secret"}


def local_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("192.168.1.1", 9))  # no packet is sent: picks the interface of the LAN
        return s.getsockname()[0]
    finally:
        s.close()


class Phone:
    """A phone that takes commands and reports events (READY, REG, STATE, MODE, ERR) line by line."""

    def __init__(self, name):
        self.name = name
        self.events = queue.Queue()
        self.history = []
        self.state = "idle"
        self.address = None  # ip:port for direct calls

    def _line(self, line):
        line = line.strip()
        if not line:
            return
        self.history.append((time.time(), line))
        if line.startswith("STATE "):
            self.state = line.split()[1].lower()
        self.events.put(line)

    def send(self, command):
        raise NotImplementedError

    def expect(self, pattern, timeout=5.0):
        """Waits for an event matching pattern (a regex); returns it, or None after the timeout"""
        end = time.time() + timeout
        rx = re.compile(pattern)
        while True:
            left = end - time.time()
            if left <= 0:
                return None
            try:
                line = self.events.get(timeout=left)
            except queue.Empty:
                return None
            if rx.search(line):
                return line

    def drain(self):
        while not self.events.empty():
            self.events.get_nowait()

    def wait_state(self, state, timeout=5.0):
        state = state.lower()
        end = time.time() + timeout
        while time.time() < end:
            if self.state == state:
                return True
            time.sleep(0.01)
        return self.state == state

    def target(self, direct):
        return f"{self.name}@{self.address}" if direct else self.name

    def recent(self, seconds=15):
        now = time.time()
        return [f"  {self.name}: {l}" for t, l in self.history if now - t < seconds]

    def close(self):
        pass

    def save(self, directory):
        """Writes the whole history (commands, events, device log) to <directory>/<name>.log"""
        with open(os.path.join(directory, self.name + ".log"), "w") as f:
            for t, l in self.history:
                f.write(time.strftime("%H:%M:%S", time.localtime(t)) + f".{int(t * 1000) % 1000:03d} {l}\n")


class AgentPhone(Phone):
    """A desktop phone: tests/phone_agent.cpp"""

    def __init__(self, name, port, server, ip, loop_delay=1):
        super().__init__(name)
        env = dict(os.environ, AGENT_USER=name, AGENT_PASSWORD=ACCOUNTS.get(name, ""), AGENT_PORT=str(port),
                   AGENT_SERVER=server or "", AGENT_LOCAL_IP=ip, AGENT_LOOP_DELAY_MS=str(loop_delay))
        self.proc = subprocess.Popen([AGENT], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=env,
                                     bufsize=1)
        self.address = f"{ip}:{port}"
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for line in self.proc.stdout:
            self._line(line)

    def send(self, command):
        self.history.append((time.time(), "> " + command))
        self.proc.stdin.write(command + "\n")
        self.proc.stdin.flush()

    def close(self):
        try:
            self.send("quit")
            self.proc.wait(timeout=2)
        except Exception:
            self.proc.kill()


class DevicePhone(Phone):
    """The ESP32-S3 with tests/device/TelephoneSerialTest on a serial port"""

    def __init__(self, name, port_name):
        import serial  # pyserial

        super().__init__(name)
        self.serial = serial.Serial(port_name, 115200, timeout=0.1)
        self.log = []
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        buffer = b""
        while True:
            try:
                data = self.serial.read(256)
            except Exception:
                return
            buffer += data
            while b"\n" in buffer:
                raw, buffer = buffer.split(b"\n", 1)
                line = raw.decode(errors="replace").strip()
                # the device's own log lines are kept for the report, the events are handled
                if re.match(r"^(READY|REG|STATE|MODE|ERR|SLOW)\b", line):
                    self._line(line)
                elif line:
                    self.history.append((time.time(), "log " + line))

    def send(self, command):
        self.history.append((time.time(), "> " + command))
        self.serial.write((command + "\n").encode())
        self.serial.flush()

    def login(self, password, server, timeout=30):
        """Applies the settings of the account; waits for the registration (server) or direct mode"""
        self.drain()
        start = time.time()
        self.send(f"login {self.name} {password} {server or ''}".strip())
        if server:
            # REG ok comes only when the flag changes: a phone registered before logs it instead
            end = start + timeout
            while time.time() < end:
                if any(t >= start and (l == "REG ok" or "SipClient: registered" in l) for t, l in self.history):
                    return True
                time.sleep(0.05)
            return False
        # MODE direct comes only when the mode changes: a phone in direct mode before logs the start
        end = start + timeout
        while not any(t >= start and (l == "MODE direct" or "start without a server" in l) for t, l in self.history):
            if time.time() > end:
                return False
            time.sleep(0.05)
        # a search for the server that ran before the login may restart the client once more: the
        # calls start when the client has not restarted for a while
        quiet_until = time.time() + 4.0
        end = time.time() + timeout
        seen = len(self.history)
        while time.time() < min(quiet_until, end):
            if any("start without a server" in l for _, l in self.history[seen:]):
                seen = len(self.history)
                quiet_until = time.time() + 4.0
            time.sleep(0.1)
        return True

    def fetch_ip(self, timeout=20):
        self.send("ip")
        line = self.expect(r"^READY \d", timeout)
        return line.split()[1] if line else None


class Run:
    def __init__(self, direct, ring_timeout):
        self.direct = direct
        self.ring_timeout = ring_timeout
        self.failures = []
        self.passed = 0

    def check(self, ok, what, phones):
        if ok:
            return True
        lines = [f"FAIL {what}"]
        for p in phones:
            lines.append(f"  {p.name} state={p.state}")
            lines += p.recent()
        self.failures.append("\n".join(lines))
        print("\n".join(lines))
        return False

    def settle(self, phones, timeout=5.0):
        """All phones idle again (a failed scenario hangs up what is left)"""
        if all(p.wait_state("Idle", timeout) for p in phones):
            return True
        for p in phones:
            if p.state != "idle":
                p.send("hangup")
        return all(p.wait_state("Idle", 5.0) for p in phones)

    def rings(self, caller, callee, label):
        """caller calls callee: the callee shows the incoming call and the caller sees it ringing"""
        caller.send("call " + callee.target(self.direct))
        ok = callee.wait_state("Incoming", self.ring_timeout)
        if not self.check(ok, f"{label}: {callee.name} does not ring", [caller, callee]):
            return False
        ok = caller.wait_state("Ringing", self.ring_timeout)
        return self.check(ok, f"{label}: {caller.name} does not show that {callee.name} rings", [caller, callee])

    def call_back(self, a, b, label):
        """b calls a back; a answers, both are connected, a hangs up"""
        if not self.rings(b, a, label + " call back"):
            return False
        a.send("answer")
        ok = a.wait_state("Connected", 5) and b.wait_state("Connected", 5)
        if not self.check(ok, f"{label} call back: not connected", [a, b]):
            return False
        a.send("hangup")
        return self.check(self.settle([a, b]), f"{label} call back: not idle after the hangup", [a, b])

    def scenario(self, name, a, b, ending, pause):
        """a calls b, the call ends (ending), b calls a back after pause seconds"""
        label = f"{name} [{a.name}->{b.name}, {ending}, pause {pause}s]"
        if not self.settle([a, b]):
            self.check(False, f"{label}: phones not idle at the start", [a, b])
            return
        if not self.rings(a, b, label):
            self.settle([a, b])
            return
        if ending == "reject":
            b.send("reject")
        elif ending == "cancel":
            a.send("hangup")
        elif ending == "ended":
            b.send("answer")
            if not self.check(a.wait_state("Connected", 5) and b.wait_state("Connected", 5),
                              f"{label}: not connected", [a, b]):
                self.settle([a, b])
                return
            b.send("hangup")
        if pause:
            if not self.check(self.settle([a, b]), f"{label}: not idle after the {ending}", [a, b]):
                return
            time.sleep(pause)
        else:
            b.wait_state("Idle", 5)  # the call back as soon as b is idle (a may not be yet)
        if self.call_back(a, b, label):
            self.passed += 1
        else:
            self.settle([a, b])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--server", action="store_true", help="start the desktop SipServer (else direct calls)")
    parser.add_argument("--device", help="serial port of the ESP32-S3 with TelephoneSerialTest")
    parser.add_argument("--rounds", type=int, default=3, help="repetitions of each scenario")
    parser.add_argument("--ring-timeout", type=float, default=5.0, help="seconds until a call must ring")
    parser.add_argument("--slow", type=int, default=1, help="loop delay of the desktop phones (ms)")
    parser.add_argument("--device-log", default=None, help="log level of the device: debug, info or warn")
    parser.add_argument("--ip", default=None, help="address of this computer (default: the LAN address)")
    args = parser.parse_args()

    ip = args.ip or local_ip()
    direct = not args.server
    workdir = tempfile.mkdtemp(prefix="tinysip-calls-")
    procs, phones = [], []
    server = None
    try:
        if args.server:
            with open(os.path.join(workdir, "server-users.json"), "w") as f:
                users = ",".join(f'{{"name":"{n}","password":"{p}"}}' for n, p in ACCOUNTS.items())
                f.write(f'{{"users":[{users}]}}')
            with open(os.path.join(workdir, "server-settings.json"), "w") as f:
                f.write('{"authRequired":true,"selfRegistration":false}')
            log = open(os.path.join(workdir, "server.log"), "w")
            procs.append(subprocess.Popen([SERVER], cwd=workdir, stdout=log, stderr=subprocess.STDOUT))
            server = f"{ip}:5060"
            time.sleep(1.0)

        alice = AgentPhone("alice", 5071, server, ip, args.slow)
        bob = AgentPhone("bob", 5072, server, ip, args.slow)
        phones += [alice, bob]
        for p in (alice, bob):
            if not p.expect(r"^READY", 5):
                print(f"{p.name} did not start")
                return 2
            if server and not p.expect(r"^REG ok", 10):
                print(f"{p.name} did not register")
                return 2

        pairs = [(alice, bob)]
        if args.device:
            esp = DevicePhone("esp", args.device)
            phones.append(esp)
            esp_ip = esp.fetch_ip(30)
            if not esp_ip:
                print("the device does not answer on the serial port (is TelephoneSerialTest flashed?)")
                return 2
            esp.address = f"{esp_ip}:5062"  # TINYSIP_TELEPHONE_LOCAL_PORT
            if args.device_log:
                esp.send("log " + args.device_log)
            if not esp.login(ACCOUNTS["esp"], server):
                print("the device did not register" if server else "the device is not in direct mode")
                for l in esp.recent(60):
                    print(l)
                return 2
            time.sleep(1.0)
            pairs += [(alice, esp), (esp, alice)]

        run = Run(direct, args.ring_timeout)
        mode = "through the server" if server else "direct"
        print(f"scenarios {mode}, {args.rounds} round(s), phones: {', '.join(p.name for p in phones)}")
        for r in range(args.rounds):
            for a, b in pairs:
                for ending in ("reject", "cancel", "ended"):
                    for pause in (1.0, 0):
                        run.scenario(f"round {r + 1}", a, b, ending, pause)
        total = run.passed + len(run.failures)
        print(f"{run.passed} of {total} scenario(s) passed")
        return 0 if not run.failures else 1
    finally:
        for p in phones:
            p.close()
            p.save(workdir)
        for proc in procs:
            proc.terminate()
        print(f"(work directory: {workdir})")


if __name__ == "__main__":
    sys.exit(main())
