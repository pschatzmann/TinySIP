#!/usr/bin/env python3
"""Sends one INVITE with a hand-written SIP message to a SIP server and
acknowledges the 200 OK. Independent of the TinySIP client code, so it checks
the server's proxy path with a third-party message.

usage: sip_invite.py <server-ip> <server-port> <target-user> [domain]

Exit status 0 when the call is answered (200 OK) and acknowledged.
"""
import random
import re
import socket
import sys
import time


def main() -> int:
    server = (sys.argv[1], int(sys.argv[2]))
    target = sys.argv[3]
    domain = sys.argv[4] if len(sys.argv) > 4 else server[0]

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", 0))
    sock.settimeout(3)
    port = sock.getsockname()[1]

    call_id = f"invite{random.randint(10000, 99999)}@interop"
    from_tag = f"t{random.randint(1000, 9999)}"
    branch = f"z9hG4bKinv{random.randint(100000, 999999)}"
    sdp = (
        "v=0\r\no=- 1 1 IN IP4 127.0.0.1\r\ns=-\r\nc=IN IP4 127.0.0.1\r\nt=0 0\r\n"
        "m=audio 40000 RTP/AVP 0\r\na=rtpmap:0 PCMU/8000\r\n"
    )
    invite = (
        f"INVITE sip:{target}@{domain} SIP/2.0\r\n"
        f"Via: SIP/2.0/UDP 127.0.0.1:{port};branch={branch}\r\n"
        "Max-Forwards: 70\r\n"
        f"From: <sip:interop@{domain}>;tag={from_tag}\r\n"
        f"To: <sip:{target}@{domain}>\r\n"
        f"Call-ID: {call_id}\r\n"
        "CSeq: 1 INVITE\r\n"
        f"Contact: <sip:interop@127.0.0.1:{port}>\r\n"
        "Content-Type: application/sdp\r\n"
        f"Content-Length: {len(sdp)}\r\n\r\n{sdp}"
    )
    sock.sendto(invite.encode(), server)
    print("INVITE sent")

    deadline = time.time() + 8
    while time.time() < deadline:
        try:
            data, _ = sock.recvfrom(4096)
        except socket.timeout:
            break
        text = data.decode(errors="replace")
        print("received:", text.split("\r\n")[0])
        if not text.startswith("SIP/2.0 200"):
            continue
        # The To header of the 200 carries the tag the callee chose
        m = re.search(r"^To:.*?;tag=([^;\r\n]+)", text, re.MULTILINE)
        to_tag = m.group(1) if m else ""
        ack = (
            f"ACK sip:{target}@{domain} SIP/2.0\r\n"
            f"Via: SIP/2.0/UDP 127.0.0.1:{port};branch={branch}-ack\r\n"
            "Max-Forwards: 70\r\n"
            f"From: <sip:interop@{domain}>;tag={from_tag}\r\n"
            f"To: <sip:{target}@{domain}>;tag={to_tag}\r\n"
            f"Call-ID: {call_id}\r\n"
            "CSeq: 1 ACK\r\n"
            "Content-Length: 0\r\n\r\n"
        )
        sock.sendto(ack.encode(), server)
        print("ACK sent")
        print("RESULT: call answered and acknowledged")
        return 0

    print("RESULT: no 200 OK")
    return 1


if __name__ == "__main__":
    sys.exit(main())
