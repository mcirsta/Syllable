#!/usr/bin/env python3
"""Prepare disposable Release disks or run their manual QEMU comparison."""
import argparse
import json
import os
from pathlib import Path
import select
import shutil
import socket
import subprocess as sp
import time

TESTS = Path(__file__).resolve().parents[1] / "system/sys/kernel/kernel/tests"
CPUS = ("i686", "sse2")


def sizes(build):
    root = build / "image/root"
    modules = (build / "release_modules.txt").read_text().split(",")
    result = {
        "kernel": (build / "kernel/kernel.so").stat().st_size,
        "drivers": sum(Path(m.rsplit(" /system/", 1)[0]).stat().st_size for m in modules),
        "root": sum(p.stat().st_size for p in root.rglob("*") if not p.is_symlink() and p.is_file()),
        "iso": (build / "image/syllable.iso").stat().st_size,
    }
    for name in ("appserver", "desktop", "aterm", "FileBrowser", "aedit"):
        result[name] = (root / "usr/bin" / name).stat().st_size
    for name in ("libsyllable.so.8", "libjpeg.so.62"):
        result[name] = (root / "usr/lib" / name).stat().st_size
    return result


def prepare(out, builds, vhd):
    out.mkdir(parents=True, exist_ok=False)
    files = {"profile-setup": TESTS / "profile-setup.sh", "profile-run": TESTS / "profile-run.sh"}
    for cpu, build in builds.items():
        for marker in ("cpu-profile", "image/root/etc/cpu-profile"):
            if (build / marker).read_text() != cpu + "\n":
                raise ValueError(f"{build}: wrong {marker}")
        cache = (build / "CMakeCache.txt").read_text().splitlines()
        for setting in ("CMAKE_BUILD_TYPE:STRING=Release", "SYLLABLE_LOCK_ORDER:BOOL=OFF",
                        "SYLLABLE_SWAP_TEST:BOOL=OFF", "SYLLABLE_CPU:STRING=" + cpu):
            if setting not in cache:
                raise ValueError(f"{build}: expected {setting}")
        names = "appbench cpubench workbench drawbench simdbench renderer".split()
        sp.run(["cmake", "--build", build, "--target", *["disk_program_" + n for n in names]], check=True)
        for name in names:
            if name != "appbench":
                files[cpu + "-" + name] = build / "disk_programs" / name
        files[cpu + "-jpeg"] = build / "jpeg_test/jpeg"
    (out / "sizes.json").write_text(json.dumps({cpu: sizes(b) for cpu, b in builds.items()}, indent=2))
    # Same observer on both systems, independently of client order.
    files["stamp"] = files["i686-cpubench"]
    files["appbench"] = builds["i686"] / "disk_programs/appbench"
    for cpu, build in builds.items():
        disk = out / (cpu + ".img")
        shutil.copyfile(build / "image/syllable.img", disk)
        afs = [build / "host/afscp", "-o", "17825792", disk]
        for name, path in files.items():
            sp.run([*afs, "put", path, "/" + name], check=True)
        if vhd:
            sp.run(["qemu-img", "convert", "-f", "raw", "-O", "vpc", "-o",
                    "subformat=fixed,force_size=on", disk, out / (cpu + ".vhd")], check=True)


def boot(disk, folder, clients):
    folder.mkdir()
    with (folder / "serial1.txt").open("wb") as log, sp.Popen([
        "qemu-system-i386", "-accel", "tcg", "-cpu", "qemu32", "-smp", "2", "-m", "512",
        "-drive", f"file={disk},format=raw,snapshot=on", "-display", "none", "-vga", "std",
        "-no-reboot", "-serial", "stdio", "-serial", "file:" + str(folder / "serial2.txt"),
        "-monitor", "unix:" + str(folder / "monitor") + ",server,nowait"
    ], stdin=sp.PIPE, stdout=sp.PIPE) as guest:
        def wait(mark, timeout=30):
            data = b""
            end = time.monotonic() + timeout
            while mark not in data:
                if not select.select([guest.stdout], [], [], max(0, end - time.monotonic()))[0]:
                    raise TimeoutError(data[-300:])
                chunk = os.read(guest.stdout.fileno(), 4096)
                if not chunk:
                    raise RuntimeError(data[-300:])
                log.write(chunk)
                log.flush()
                data += chunk
            return data

        def say(line):
            guest.stdin.write((line + "\n").encode())
            guest.stdin.flush()

        try:
            wait(b"# ")
            time.sleep(3)
            say("sh /boot/profile-setup")
            wait(b"setup-complete")
            with socket.socket(socket.AF_UNIX) as keyboard:
                keyboard.connect(str(folder / "monitor"))
                for key in [*"syllable", "ret"]:
                    keyboard.sendall(f"sendkey {key} 1\n".encode())
                    time.sleep(0.06)
            say("sh /boot/profile-run " + " ".join(clients) + " short; echo result-$((42+$?))")
            data = wait(b"\nresult-", 300)
            if b"profile-complete" not in data:
                raise RuntimeError(data[-300:])
            say("poweroff -f")
            guest.wait(timeout=30)
        finally:
            if guest.poll() is None:
                guest.kill()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--prepare", nargs=2, type=Path, metavar=("I686", "SSE2"))
    parser.add_argument("--vhd", action="store_true")
    parser.add_argument("--qemu", action="store_true")
    args = parser.parse_args()
    if not (args.prepare or args.qemu) or (args.vhd and not args.prepare):
        parser.error("use --prepare I686 SSE2 [--vhd] and/or --qemu")
    if args.prepare:
        prepare(args.out, dict(zip(CPUS, args.prepare)), args.vhd)
    if args.qemu:
        for index, cpu in enumerate((*CPUS, *reversed(CPUS))):
            dest = args.out / f"qemu-{index}-{cpu}"
            print(dest, flush=True)
            boot(args.out / (cpu + ".img"), dest, CPUS if index < 2 else CPUS[::-1])
