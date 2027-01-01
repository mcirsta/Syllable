#!/usr/bin/env python3
"""Check the CTest results and report installed sizes and guest observations."""
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

build = Path(sys.argv[1])
cpu, kind = sys.argv[2:]
if cpu not in ("i686", "sse2") or kind not in ("release", "diagnostic"):
    sys.exit("Expected BUILD i686|sse2 release|diagnostic")
for marker in ("cpu-profile", "image/root/etc/cpu-profile"):
    if (build / marker).read_bytes() != (cpu + "\n").encode():
        sys.exit(f"Wrong profile in {marker}")

required = set("""
    kernel_instructions user_instructions user_instruction_fixtures
    cpu_state cpu_state_dynamic cxx cxx_dynamic jpeg libs libsyllable
    boot_disk desktop renderer image
""".split())
if cpu == "i686":
    required.update("cpu_state_x87 cpu_state_pentium2 cpu_state_pentium3 cxx_dynamic_x87 jpeg_no_fxsr".split())
else:
    required.add("cpu_reject")
guests = set()
if kind == "release":
    guests.add("cpu_max")
    required.add("cpu_toolchain")
    if cpu == "i686":
        guests.update(("cpu_x87", "cpu_pentium2", "cpu_pentium3", "cpu_no_fxsr"))
        required.update(("cpu_profile_missing", "cpu_profile_malformed"))
    else:
        required.update("cpu_reject_x87 cpu_reject_pentium2 cpu_reject_no_fxsr".split())

required.update(guests)
passed = set()
for test in ET.parse(build / "results.xml").iter("testcase"):
    if test.get("status") == "run" and all(test.find(tag) is None for tag in ("skipped", "failure", "error")):
        passed.add(test.attrib["name"])
missing = {name + "_test" for name in required} - passed
if missing:
    sys.exit("CPU coverage missing or failed: " + ", ".join(sorted(missing)))

# Sum the modules that go on the image, excluding the test drivers.
modules = (build / "release_modules.txt").read_text().split(",")
root = build / "image/root"
sizes = {
    "kernel": (build / "kernel/kernel.so").stat().st_size,
    "drivers": sum(Path(entry.rsplit(" /system/", 1)[0]).stat().st_size for entry in modules),
    "appserver": (root / "usr/bin/appserver").stat().st_size,
    "libsyllable": (root / "usr/lib/libsyllable.so.8").stat().st_size,
    "root files": sum(p.stat().st_size for p in root.rglob("*") if not p.is_symlink() and p.is_file()),
    "ISO": (build / "image/syllable.iso").stat().st_size,
}

# Release bytes at 1859ace00. Stages 3F and 3G rebased only root files and ISO
# for the approved player and codec additions (docs/budgets.md).
baseline = {
    "i686": (688500, 2010028, 459416, 1615428, 31187589, 32419840),
    "sse2": (688500, 2010028, 475800, 1611332, 32915409, 34148352),
}
regressions = []
print(f"{cpu} {kind}, {len(passed)} tests passed, {len(modules)} drivers")
for (name, size), limit in zip(sizes.items(), baseline[cpu], strict=True):
    change = f" ({100 * (size / limit - 1):+.2f}%)" if kind == "release" else ""
    print(f"{name}: {size} bytes{change}")
    if kind == "release" and size * 100 > limit * 105:
        regressions.append(name)


def report(test, pattern):
    text = (build / test / "run/test.out").read_text(errors="replace")
    match = re.search(pattern, text)
    if not match:
        sys.exit(f"Missing observation in {test}: {pattern}")
    print(test, match.group())


for test in sorted(guests | {"desktop"}):
    report(test + "_test", r"desktop uptime_ms=[0-9]+ used_KiB=[0-9]+")
for test in sorted(guests | {"renderer"}):
    report(test + "_test", r"renderer CPU [0-9a-f]+ selected \w+\nCPU paths [^\n]+")
if regressions:
    sys.exit("Release size increased by more than 5%: " + ", ".join(regressions))
