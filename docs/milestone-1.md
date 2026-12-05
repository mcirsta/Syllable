# Milestone 1: rebuild the original kernel with modern tools

**Status:** 2026-12-05. Steps 1 and 3 are done (GCC 16; clang not yet). Steps 4, 5 and 6 are done. `kernel.so` boots in QEMU with `eth_if`, `pci`, `ata`, `ata_pci` and `afs` as boot modules: the PCI bus finds QEMU's six devices, the ATA bus finds the DVD-ROM drive, and `afs` initialises. The boot stops at the mount of the boot file system, because there is no disk yet (step 7). The build starts at `system/sys/kernel/CMakeLists.txt`.

`ctest` runs three tests: a behaviour test for the kernel's `lib/` code and `timecalc.c` (`kernel/tests/lib_test.c`), a test for the afs float and double key comparison (`fs/afs/tests/keycmp_test.c`), and the QEMU boot test, which checks the serial log (`kernel/tests/boot_test.cmake`).

Drivers need no custom compiler. The old Syllable GCC option `-kernel` meant `-D__KERNEL__ -shared -nostdlib -lkernel` plus the static libgcc. The CMake target `kernel_module` carries the same settings, with `--hash-style=sysv` because the kernel's loader reads `.hash` only, and `-Bsymbolic --no-undefined` as the old compiler passed them. Drivers are passed to QEMU as multiboot modules: `-initrd "file /system/drivers/..."`. The file's own path must not contain `/drivers/`.

`kernel.so` is linked with `-z noseparate-code`. Without it the linker adds a segment with a load address below 1 MB, and QEMU's loader then overwrites the BIOS ROM, which breaks real-mode BIOS calls.

The kernel and drivers are built with `-mgeneral-regs-only`, which the original build did not have: kernel code does not use the FPU. Code that used floating point is rewritten with integers (`timecalc.c`, the afs key comparison). Not yet built, and containing `float` or `double`: `drivers/misc/cpia`, `drivers/net/3c59x`, `fs/bfs`, `fs/ntfs`.

Serial log: boot with `-append "debug_port=1 debug_baudrate=115200 debug_plaintext=true"`; the kernel's default debug port is COM2.

Behaviour changes so far, each a bug fix approved by the owner: `get_system_info` returns 0 to in-kernel callers; `%ld` prints negative values; `SecToClock()` uses integer arithmetic and no longer returns a time one second late; afs compares float and double keys as integers, so equal infinities are equal and NaN keys have a fixed position; the pci driver reports telephony devices as `DEVICE_UNKNOWN` instead of an undefined value.

**Goal:** the unchanged Syllable 0.6.7 i386 kernel, built with current GCC or clang through CMake on Arch Linux (WSL2), boots in QEMU. No behaviour changes.

## Steps

Each step must work before the next one starts.

1. **Host.** Arch in WSL2 with `gcc clang lld cmake ninja nasm qemu-system-x86 gdb git`. **Done 2026-12-05** (GCC 16.2, clang 23.1, CMake 4.5, QEMU 11.1). Arch's `gcc` package already includes the 32-bit `libgcc.a`, so `[multilib]` is not needed; a freestanding `-m32` test program compiled and linked.
2. **Repository.** A public fork of `SyllableOS/Syllable` on GitHub, cloned inside the Linux filesystem with full history, with `CLAUDE.md` and `docs/` in it. **Done 2026-12-05:** `github.com/mcirsta/Syllable`, checked out at `~/syllable` in WSL (`origin` is the fork, `upstream` the original).
3. **Kernel compiles.** One `CMakeLists.txt` for `system/sys/kernel/kernel`, listing the same objects as the old Makefile. Flags: `-m32 -ffreestanding -fno-pic -std=gnu99 -fno-strict-aliasing -D__KERNEL__ -D__BUILD_KERNEL__`. NASM builds `smp_entry.asm`, and a CMake rule replaces `bintohex`. Fix compile errors one small commit at a time, with no behaviour changes.
4. **Kernel links.** `ld -m elf_i386 -T kernel.lnk` produces `kernel.so`. Generate `libkernel.so` from the `KSYMBOL` lines in `ksyms.c` with a CMake script.
5. **Kernel boots alone.** `qemu-system-i386 -kernel kernel.so -serial stdio` shows the kernel's boot log on the serial port, up to the point where it looks for a root disk.
6. **Boot drivers build.** The drivers the boot needs: `pci`, `ata`, `ata_pci`, `afs`, and the `eth_if` module. Same approach, one driver at a time. **Done 2026-12-05.**
7. **System boots.** Take the released 0.6.7 CD image, replace its kernel and boot drivers with ours, and boot it in QEMU to the desktop.

**Done when:** step 7 reaches the desktop, the serial log is clean, and the same boot runs as a CI job.

## Flags and checks

Compiler flags that cover for code problems are removed and the code is fixed (see [development-practice.md](development-practice.md), rule 4). Three checks support that:

1. **Aliasing.** The kernel and drivers keep `-fno-strict-aliasing` (owner's decision, 2026-12-05), so no aliasing audit is part of this milestone. Removing the flag is planned for later, after the system boots and has tests. The method is to compare each file's object code with and without the flag, review the files that differ, and build with the strictest `-Wstrict-aliasing` level. `-Wcast-align` stays on, because misaligned access matters for the later 64-bit port.
2. **UBSan debug build, after step 5.** A separate kernel build with `-fsanitize=undefined` and a small handler file (about 200–300 lines) that prints file and line to the serial log. CI boots it. The normal kernel is not affected.
3. **Host-side sanitizer tests, as we touch the code.** Self-contained kernel pieces (string functions, `vsprintf`, `qsort`) are also compiled as ordinary Linux test programs and run under clang's address, undefined-behaviour and type sanitizers.

KASAN is out of scope for this milestone.

## Userland in this milestone

Milestone 1 does not rebuild the userland (glibc, appserver, libsyllable, apps). It uses the binaries from the released image, because rebuilding them needs the glibc port, which exists only as Builder patches. The released image is still listed on the Syllable site (`SyllableDesktop-0.6.7-1.i586.iso.7z`, 93 MB, hosted on SourceForge); the download link has not been tested.

Rebuilding the userland is milestone 2. It includes the libc decision (port musl, or revive the glibc port).

## Open risks

- **ABI match.** Our kernel must accept the released drivers and userland unchanged: same exported symbols, same structure layouts, same syscall numbers. The repository head is slightly newer than the 0.6.7 release, so a mismatch is possible. If one appears, check out the commit the release was built from.
- **Released userland on a new kernel build.** A different compiler can expose latent bugs (undefined behaviour, inline assembly). Fix these in the kernel without changing behaviour, and record each one.
- **GRUB.** The released CD boots through GRUB legacy. We keep that for step 7 and do not rebuild GRUB.

## After milestone 1

Record the baseline numbers from [lightweight-policy.md](lightweight-policy.md) into `docs/budgets.md`. Then remove the exotic tooling (Builder, REBOL, Perl scripts) in its own commits.
