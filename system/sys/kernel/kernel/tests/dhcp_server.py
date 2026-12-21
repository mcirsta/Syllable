#!/usr/bin/env python3
# For dhcp_lease_test: a DHCP server for the guest's dhcpc
# (../../../apps/utils/dhcpc), which follows a script of its own and checks
# what the client asks at each step.
#
#   dhcp_server.py RESULT -- command...
#
# The exit status is 0 when every check passed. The command, run_qemu.sh
# with QEMU, gets a network card, rtl8139, whose frames come and go through a
# UDP socket here (QEMU's dgram netdev), as in net_input.py.
import os
import socket
import struct
import subprocess
import sys
import time

GUEST_MAC = bytes.fromhex("525400123456")
SERVER_MAC = bytes.fromhex("525400aabbcc")
ALL_MAC = b"\xff" * 6
SERVER = socket.inet_aton("10.0.3.2")
MASK = socket.inet_aton("255.255.255.0")
NAMES = socket.inet_aton("10.0.3.3") + socket.inet_aton("10.0.3.4")
FIRST = socket.inet_aton("10.0.3.20")
SECOND = socket.inet_aton("10.0.3.21")
NOBODY = b"\0" * 4
ALL = b"\xff" * 4
COOKIE = b"\x63\x82\x53\x63"
DISCOVER, OFFER, REQUEST, DECLINE, ACK, NAK, RELEASE = range(1, 8)
LEASE = 8


def checksum(data):
    if len(data) % 2:
        data += b"\0"
    total = sum(struct.unpack("!%dH" % (len(data) // 2), data))
    while total >> 16:
        total = (total & 0xffff) + (total >> 16)
    return ~total & 0xffff


class Message:
    """What the client sent, or None in kind for what is no DHCP message"""
    def __init__(self, frame):
        self.kind = None
        self.time = time.monotonic()
        if len(frame) < 14 + 20 + 8 + 240 or frame[12:14] != b"\x08\0" or frame[23] != 17:
            return
        ihl = (frame[14] & 0xf) * 4
        udp = frame[14 + ihl:]
        source, port = struct.unpack("!HH", udp[:4])
        body = udp[8:]
        if (source, port) != (68, 67) or body[236:240] != COOKIE:
            return
        self.unicast = frame[:6] == SERVER_MAC and frame[30:34] == SERVER
        self.sender = frame[26:30]
        self.id = body[4:8]
        self.broadcast_flag = body[10:12] == b"\x80\0"
        self.client = body[12:16]
        self.mac = body[28:34]
        self.options = {}
        rest = body[240:]
        while rest and rest[0] != 255:
            if rest[0] == 0:
                rest = rest[1:]
                continue
            self.options[rest[0]] = rest[2:2 + rest[1]]
            rest = rest[2 + rest[1]:]
        self.kind = self.options.get(53, b"\0")[0]


def answer(message, kind, address, options, end=b"\xff"):
    head = struct.pack("!BBBBIHH", 2, 1, 6, 0, 0, 0, 0x8000)
    head = head[:4] + message.id + head[8:]
    body = head + NOBODY + address + NOBODY + NOBODY + GUEST_MAC + b"\0" * 10 + b"\0" * 192 + COOKIE
    body += bytes([53, 1, kind, 54, 4]) + SERVER
    for number, value in options:
        body += bytes([number, len(value)]) + value
    body += end
    to = ALL if message.client == NOBODY else message.client
    udp = struct.pack("!HHHH", 67, 68, 8 + len(body), 0) + body
    ip = struct.pack("!BBHHHBBH", 0x45, 0, 20 + len(udp), 1, 0, 64, 17, 0) + SERVER + to
    ip = ip[:10] + struct.pack("!H", checksum(ip)) + ip[12:]
    return (ALL_MAC if to == ALL else GUEST_MAC) + SERVER_MAC + b"\x08\0" + ip + udp


def lease_options(seconds):
    return [(1, MASK), (3, SERVER), (6, NAMES), (15, b"example.org"), (51, struct.pack("!I", seconds))]


def main():
    result_path = sys.argv[1]
    command = sys.argv[sys.argv.index("--") + 1:]
    host = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    host.bind(("127.0.0.1", 0))
    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    probe.bind(("127.0.0.1", 0))
    guest_port = probe.getsockname()[1]
    probe.close()
    guest = ("127.0.0.1", guest_port)
    command += ["-netdev", "dgram,id=inject,local.type=inet,local.host=127.0.0.1,local.port=%d,"
                "remote.type=inet,remote.host=127.0.0.1,remote.port=%d" % (guest_port, host.getsockname()[1]),
                "-device", "rtl8139,netdev=inject,mac=52:54:00:12:34:56"]
    qemu = subprocess.Popen(command)
    results = []
    host.settimeout(0.2)

    def check(name, good):
        results.append(("ok" if good else "FAILED", name))

    def hear(kind, name, seconds):
        """The client's next message, which must be of that kind; answers ARP"""
        end = time.monotonic() + seconds
        while time.monotonic() < end and qemu.poll() is None:
            try:
                frame = host.recv(2048)
            except socket.timeout:
                continue
            if frame[12:14] == b"\x08\x06" and frame[20:22] == b"\0\x01" and frame[38:42] == SERVER:
                host.sendto(frame[6:12] + SERVER_MAC + b"\x08\x06" + frame[14:20] + b"\0\x02"
                            + SERVER_MAC + SERVER + frame[22:32], guest)
                continue
            message = Message(frame)
            if message.kind is None:
                continue
            check(name, message.kind == kind)
            return message if message.kind == kind else None
        check(name + " (nothing came)", False)
        return None

    def say(*args, **more):
        host.sendto(answer(*args, **more), guest)

    def script():
        lost = hear(DISCOVER, "asks for an offer", 100)
        if not lost:
            return
        check("names itself by its card", lost.options.get(61) == b"\x01" + GUEST_MAC and lost.mac == GUEST_MAC)
        check("wants a broadcast", lost.broadcast_flag and lost.client == NOBODY and lost.sender == NOBODY)
        first = hear(DISCOVER, "asks again without an answer", 10)
        if not first:
            return
        check("after two seconds", 1.5 < first.time - lost.time < 4)
        check("with the same number", first.id == lost.id)

        # no offers: one for another client, one that runs past its end
        wrong = Message.__new__(Message)
        wrong.id, wrong.client = b"\1\2\3\4", NOBODY
        say(wrong, OFFER, FIRST, lease_options(LEASE))
        say(first, OFFER, FIRST, lease_options(LEASE)[:2], end=bytes([51, 200, 1]))
        request = hear(REQUEST, "takes the offer", 5)
        if not request:
            return
        check("from this server", request.options.get(54) == SERVER and request.options.get(50) == FIRST)
        say(request, NAK, NOBODY, [])
        again = hear(DISCOVER, "asks anew after a refusal", 10)
        if not again:
            return
        say(again, OFFER, FIRST, lease_options(LEASE))
        request = hear(REQUEST, "takes the second offer", 5)
        if not request:
            return
        say(request, ACK, FIRST, lease_options(LEASE))

        renewal = hear(REQUEST, "asks for more time", 10)
        if not renewal:
            return
        check("at half of it", LEASE / 2 - 1 < renewal.time - request.time < LEASE / 2 + 1.5)
        check("from the server only", renewal.unicast and renewal.client == FIRST and 54 not in renewal.options
              and 50 not in renewal.options)
        say(renewal, ACK, FIRST, lease_options(LEASE))
        silent = hear(REQUEST, "asks for more time again", 10)
        if not silent:
            return
        check("at half of the new time", LEASE / 2 - 1 < silent.time - renewal.time < LEASE / 2 + 1.5)
        rebind = hear(REQUEST, "then asks everybody", 10)
        if not rebind:
            return
        check("at 7/8 of it", not rebind.unicast and rebind.client == FIRST
              and LEASE * 7 / 8 - 1 < rebind.time - renewal.time < LEASE * 7 / 8 + 1.5)
        lost = hear(DISCOVER, "begins anew when the time is over", 10)
        if not lost:
            return
        check("without the address", lost.client == NOBODY and lost.sender == NOBODY
              and LEASE - 1 < lost.time - renewal.time < LEASE + 1.5)
        time.sleep(1)           # the guest looks at the state now and then
        say(lost, OFFER, SECOND, lease_options(3600))
        request = hear(REQUEST, "takes the last offer", 5)
        if not request:
            return
        say(request, ACK, SECOND, lease_options(3600))
        release = hear(RELEASE, "gives the address back", 20)
        if release:
            check("naming the server", release.client == SECOND and release.options.get(54) == SERVER)

    script()
    if any(state != "ok" for state, _ in results):
        # let the guest print what it has
        time.sleep(1)
    qemu.wait()
    with open(result_path, "w") as out:
        for state, name in results:
            out.write("%s: %s\n" % (state, name))
    bad = not results or any(state != "ok" for state, _ in results)
    sys.exit(1 if bad else 0)


main()
