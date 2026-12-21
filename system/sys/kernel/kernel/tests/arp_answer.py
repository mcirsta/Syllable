#!/usr/bin/env python3
# For arp_expire_test: answers every ARP request of the guest at once, for
# any address of 10.0.3.0/24 but the guest's own, so that answers come in
# while the guest drops its ARP entries (kernel/net/arp.c).
#
#   arp_answer.py RESULT -- command...
#
# The command, run_qemu.sh with QEMU, gets a network card more, rtl8139,
# whose frames come and go through a UDP socket here (QEMU's dgram netdev).
# The exit status is 0 when at least one request was answered.
import socket
import struct
import subprocess
import sys

GUEST_IP = socket.inet_aton("10.0.3.15")
NEIGHBOUR_MAC = bytes.fromhex("525400aabbcc")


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
    host.settimeout(0.2)
    answered = 0
    while qemu.poll() is None:
        try:
            f = host.recv(2048)
        except socket.timeout:
            continue
        # an ARP request (operation 1) for another address than the guest's
        if len(f) < 42 or f[12:14] != b"\x08\x06" or f[20:22] != b"\x00\x01" or f[38:42] == GUEST_IP:
            continue
        sender_mac, sender_ip, target_ip = f[22:28], f[28:32], f[38:42]
        reply = (sender_mac + NEIGHBOUR_MAC + b"\x08\x06"
                 + struct.pack("!HHBBH", 1, 0x0800, 6, 4, 2)
                 + NEIGHBOUR_MAC + target_ip + sender_mac + sender_ip)
        host.sendto(reply, guest)
        answered += 1
    with open(result_path, "w") as out:
        out.write("ARP requests answered: %d\n" % answered)
    sys.exit(0 if answered > 0 and qemu.returncode == 0 else 1)


main()
