#!/usr/bin/env python3
# For net_input_test: sends the guest Ethernet frames whose lengths lie
# (kernel/net/eth_interface.c, arp.c, ip.c, udp.c, tcp_input.c), and checks
# that it still answers afterwards.
#
#   net_input.py RESULT -- command...
#
# The exit status is 0 when every check passed.
#
# The command, run_qemu.sh with QEMU, gets a network card more, rtl8139,
# whose frames come and go through a UDP socket here (QEMU's dgram netdev).
# The guest's start-up script gives the card the address 10.0.3.15 and
# listens on UDP port 7000 (net_input_test.sh). Once the guest answers ARP,
# the bad frames are sent; then ARP, a ping and a datagram to port 7000
# that the guest prints must still get through. RESULT gets a line for
# each of these checks.
import os
import socket
import struct
import subprocess
import sys
import time

GUEST_MAC = bytes.fromhex("525400123456")
HOST_MAC = bytes.fromhex("525400aabbcc")
GUEST_IP = socket.inet_aton("10.0.3.15")
HOST_IP = socket.inet_aton("10.0.3.2")
UDP_PORT = 7000


def checksum(data):
    if len(data) % 2:
        data += b"\0"
    total = sum(struct.unpack("!%dH" % (len(data) // 2), data))
    while total >> 16:
        total = (total & 0xffff) + (total >> 16)
    return ~total & 0xffff


def ether(proto, payload):
    return GUEST_MAC + HOST_MAC + struct.pack("!H", proto) + payload


def arp_request():
    return ether(0x0806, struct.pack("!HHBBH", 1, 0x0800, 6, 4, 1)
                 + HOST_MAC + HOST_IP + b"\0" * 6 + GUEST_IP)


def ip_header(proto, payload_len, ihl=5, total=None, version=4, ident=1):
    if total is None:
        total = ihl * 4 + payload_len
    hdr = struct.pack("!BBHHHBBH4s4s", (version << 4) | ihl, 0, total, ident,
                      0, 64, proto, 0, HOST_IP, GUEST_IP)
    hdr += b"\0" * (ihl * 4 - 20)
    return hdr[:10] + struct.pack("!H", checksum(hdr)) + hdr[12:]


def ip(proto, payload, **kw):
    return ether(0x0800, ip_header(proto, len(payload), **kw) + payload)


def udp(payload, size=None, port=UDP_PORT):
    if size is None:
        size = 8 + len(payload)
    seg = struct.pack("!HHHH", 5000, port, size, 0) + payload
    pseudo = HOST_IP + GUEST_IP + struct.pack("!BBH", 0, 17, len(seg))
    csum = checksum(pseudo + seg) or 0xffff
    return seg[:6] + struct.pack("!H", csum) + seg[8:]


def icmp_echo(ident, data=b"syllable"):
    msg = struct.pack("!BBHHH", 8, 0, 0, ident, 1) + data
    return msg[:2] + struct.pack("!H", checksum(msg)) + msg[4:]


def bad_frames():
    tcp_long_offset = struct.pack("!HHIIBBHHH", 5000, 81, 1, 0, 0xf0, 0x02, 8192, 0, 0)
    frames = [
        ("frame shorter than its Ethernet header", GUEST_MAC + HOST_MAC[:1]),
        ("ARP frame shorter than an ARP header", ether(0x0806, struct.pack("!HHBBH", 1, 0x0800, 6, 4, 1))),
        ("IP frame shorter than an IP header", ether(0x0800, b"\x45\0\0\x14\0\1")),
        ("IP header longer than the frame", ip(17, b"\0" * 8, ihl=15, total=68)[:14 + 28]),
        ("IP length longer than the frame", ip(17, udp(b"x" * 4), total=1500)),
        ("IP length shorter than its header", ip(17, udp(b"x" * 4), total=10)),
        ("IP header length under 20", ip(17, udp(b"x" * 4), ihl=4)),
        ("IP version 6 in an IPv4 frame", ip(17, udp(b"x" * 4), version=6)),
        ("UDP length longer than the packet", ip(17, udp(b"x" * 4, size=1400))),
        ("UDP length under 8", ip(17, udp(b"x" * 4, size=4))),
        ("UDP packet shorter than its header", ip(17, b"\x13\x88\x1b")),
        ("TCP offset longer than the segment", ip(6, tcp_long_offset)),
        ("TCP segment shorter than its header", ip(6, tcp_long_offset[:8])),
        ("ICMP message shorter than its header", ip(1, b"\x08\0")),
    ]
    return frames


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

    def wait_for(test, seconds, resend=None):
        end = time.time() + seconds
        next_send = 0
        while time.time() < end and qemu.poll() is None:
            if resend is not None and time.time() >= next_send:
                host.sendto(resend, guest)
                next_send = time.time() + 1
            try:
                frame = host.recv(2048)
            except socket.timeout:
                continue
            if test(frame):
                return True
        return False

    def is_arp_reply(f):
        return len(f) >= 42 and f[12:14] == b"\x08\x06" and f[20:22] == b"\x00\x02" and f[28:32] == GUEST_IP

    def is_echo_reply(ident):
        def test(f):
            if len(f) < 42 or f[12:14] != b"\x08\x00" or f[23] != 1:
                return False
            ihl = (f[14] & 0xf) * 4
            icmp = f[14 + ihl:]
            # a host drops an answer whose checksums are wrong
            size = struct.unpack("!H", f[16:18])[0]
            return (len(icmp) >= 8 and icmp[0] == 0 and struct.unpack("!H", icmp[4:6])[0] == ident
                    and checksum(f[14:14 + ihl]) == 0 and checksum(f[14 + ihl:14 + size]) == 0)
        return test

    # as long as the guest runs: a slow kernel, as that of the lock order
    # checker, takes long to start
    up = wait_for(is_arp_reply, 24 * 3600, resend=arp_request())
    results.append("ARP before the bad frames: %s" % ("answered" if up else "no answer"))
    if up:
        frames = bad_frames()
        for name, frame in frames:
            for i in range(3):
                host.sendto(frame, guest)
            time.sleep(0.05)
        results.append("bad frames sent: %d" % len(frames))
        time.sleep(1)
        ok = wait_for(is_arp_reply, 10, resend=arp_request())
        results.append("ARP after the bad frames: %s" % ("answered" if ok else "no answer"))
        ok = wait_for(is_echo_reply(0x1234), 10, resend=ip(1, icmp_echo(0x1234)))
        results.append("ping after the bad frames: %s" % ("answered" if ok else "no answer"))
        for i in range(5):
            host.sendto(ip(17, udp(b"after the bad frames\n"), ident=100 + i), guest)
            time.sleep(0.5)
    with open(result_path, "w") as f:
        f.write("\n".join(results) + "\n")
    qemu.wait()
    print("\n".join(results))
    return 0 if len(results) == 4 and "no answer" not in "".join(results) else 1


if __name__ == "__main__":
    sys.exit(main())
