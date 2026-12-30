#!/usr/bin/env python3
"""Validate a complete manual profile matrix and compare like-for-like budgets."""
import argparse
import csv
import json
import math
from pathlib import Path
import re
from statistics import median
import sys

TESTS = Path(__file__).resolve().parents[1] / "system/sys/kernel/kernel/tests"
CPUS = ("i686", "sse2")
GROUPS = {
    "cpu": "pipe pipe-x87 pipe-sse2 semaphore mutex fork",
    "math": "integer double",
    "mem0": "copy-aligned fill-aligned",
    "mem1": "copy-offset fill-offset",
    "alloc": "allocate",
    "libs": "compress decompress png-write png-read freetype",
    "simd": "jpeg-encode jpeg-decode expand565 blend-fill blend-copy glyphs pack565",
    "draw": "fill4 copy16 copy512 move",
    "gui": "scale window",
}
FIELDS = "host os client metric unit samples median mad first second".split()


def parse(folder, cpu, clients, batch):
    text = (folder / "serial1.txt").read_text(errors="replace")
    kernel = (folder / "serial2.txt").read_text(errors="replace")
    if kernel.count("syllable has logged in") != 1 or re.search(
            r"kernel panic|assertion failed|page fault at|invalid opcode", kernel, re.I):
        raise ValueError(f"{folder}: check kernel log")
    if text.count("\nprofile-complete") != 1 or text.count("\nsetup-complete") != 1:
        raise ValueError(f"{folder}: missing setup or completion")
    header, *parts = text.split("\nclient ")
    if f"sh /boot/profile-run {' '.join(clients)} {batch}" not in header:
        raise ValueError(f"{folder}: wrong batch or command")
    if f"\nprofile {cpu}\n" not in header or [p.splitlines()[0] for p in parts] != list(clients):
        raise ValueError(f"{folder}: wrong OS or client order")

    def record(prefix):
        line, = [s for s in header.splitlines() if s.startswith(prefix + " ")]
        return map(float, line[len(prefix):].split())

    start, before, end, after = record("session")
    idle, ram = record("idle")
    if not (0 < start < end < idle):
        raise ValueError(f"{folder}: inconsistent session clock")
    yield "-", "boot", "ms", [end]
    yield "-", "desktop", "ms", [end - start]
    yield "-", "desktop", "KiB", [after - before]
    yield "-", "idle", "KiB", [ram]
    for app in ("aterm", "FileBrowser", "aedit"):
        elapsed, used = record("startup " + app)
        yield "-", app, "ms", [elapsed]
        yield "-", app, "KiB", [used]

    jpeg = "\n".join((TESTS / "jpeg_test.expect").read_text().splitlines()[1:-2])
    for client, part in zip(clients, parts, strict=True):
        if not re.search(r"\nrenderer CPU [0-9a-f]+ selected SSE2\nCPU paths MMX=1 FXSR=1 SSE=1 SSE2=1\n"
                         r"renderer finished\n" + re.escape(jpeg) + "\n", part):
            raise ValueError(f"{folder}/{client}: CPU, renderer or JPEG check failed")
        for group, names in GROUPS.items():
            rows = [s.split()[1:] for s in part.splitlines() if s.startswith(group + " ")]
            if [r[0] for r in rows] != list("01234567"):
                raise ValueError(f"{folder}/{client}: incomplete or duplicate {group} rounds")
            for name, column in zip(names.split(), list(zip(*rows, strict=True))[1:], strict=True):
                values = list(map(float, column))
                if not all(math.isfinite(v) and v > 0 for v in values):
                    raise ValueError(f"{folder}/{client}: invalid {name}")
                yield client, name, "ms", values[1:]  # round zero warmed the guest


def matrix(out, hyperv):
    sizes = json.loads((out / "sizes.json").read_text())
    required = set("kernel drivers root iso appserver desktop aterm FileBrowser aedit libsyllable.so.8 libjpeg.so.62".split())
    if any(set(sizes[cpu]) != required for cpu in CPUS):
        raise ValueError("Incomplete installed sizes")
    for cpu in CPUS:
        for name, size in sizes[cpu].items():
            yield ("release", cpu, "-", name, "bytes"), [[size]]
    for host, root in (("qemu", out), ("hyperv", hyperv)):
        runs = {}
        for i, cpu in enumerate((*CPUS, *reversed(CPUS))):
            folder = root / f"{host}-{i}-{cpu}"
            clients = CPUS if i < 2 else CPUS[::-1]
            batch = "short" if host == "qemu" else "long"
            for client, name, unit, values in parse(folder, cpu, clients, batch):
                runs.setdefault((host, cpu, client, name, unit), []).append(values)
        for key, pair in runs.items():
            if len(pair) != 2:
                raise ValueError(f"Missing second run for {key}")
            yield key, pair


def report(rows, baseline):
    previous = {}
    if baseline:
        with baseline.open() as stream:
            for row in csv.DictReader(stream):
                key = tuple(row[k] for k in FIELDS[:5])
                if key in previous:
                    raise ValueError(f"Duplicate budget for {key}")
                for column in ("median", "first", "second") if row["samples"] != "1" else ("median", "first"):
                    value = float(row[column])
                    if not math.isfinite(value) or value <= 0:
                        raise ValueError(f"Invalid budget for {key}")
                previous[key] = row
        if previous.keys() != rows.keys():
            raise ValueError("Baseline and measurement sets differ")
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(FIELDS)
    blocked = False
    for key, runs in rows.items():
        values = sum(runs, [])
        if not all(math.isfinite(v) and v > 0 for v in values):
            raise ValueError(f"Invalid measurement for {key}")
        center = median(values)
        mad = median(abs(v - center) for v in values)
        boots = list(map(median, runs))
        writer.writerow([*key, len(values), f"{center:.4f}", f"{mad:.4f}",
                         f"{boots[0]:.4f}", f"{boots[1]:.4f}" if len(runs) == 2 else ""])
        if previous:
            ref = previous[key]
            if int(ref["samples"]) != len(values):
                raise ValueError(f"Sample count changed for {key}")
            old = float(ref["median"])
            if center > 1.05 * old:
                repeated = all(v > 1.05 * float(ref[k]) for v, k in zip(boots, ("first", "second")))
                blocked |= repeated
                print("BLOCK" if repeated else "RECHECK", *key,
                      f"{100 * (center / old - 1):+.2f}%", file=sys.stderr)
    return int(blocked)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--hyperv", type=Path, help="Hyper-V logs if on a separate volume")
    parser.add_argument("--compare", type=Path)
    args = parser.parse_args()
    sys.exit(report(dict(matrix(args.out, args.hyperv or args.out)), args.compare))
