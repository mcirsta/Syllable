# Milestone 1: rebuild the original kernel with modern tools

**Status:** 2026-12-06. Steps 1 to 7 work with GCC 16 (clang not yet). Our `kernel.so` with our `pci`, `ata`, `ata_pci` and `afs` boots an installed 0.6.7 in QEMU, and a log-in reaches the desktop. It also boots the released CD to the installer's terminal. Every driver and file system except `fs/bfs` now builds with CMake (milestone 1b, below); the userland is the released binaries. Our `eth_if` is loaded in place of the released one in the release tests; `network_test` pings through it. A run with another module under its path left the system without Ethernet interfaces, which shows that the kernel takes the boot module and not the file on the disk. A CI job (`.github/workflows/kernel.yml`, GitHub Actions in an Arch Linux container) builds the kernel and every driver and runs the three tests that need no released image: the plain boot test and the two library tests. The tests that boot the release stay local, because the CD image and the hand-made disk image are not in the repository. The build starts at `system/sys/kernel/CMakeLists.txt`.

The repository head is newer than the 0.6.7 release in two paths. The kernel starts `/boot/system/programs/init` (release: `/boot/system/bin/init`), and its library path has `/system/index/framework/libraries/` (release: `/system/indexes/lib/`). We keep the head source and adapt the test images (owner's decision, 2026-12-06).

Two optional tests boot the release. They need files that are not in the repository:

- `cd_boot_test` exists when `SYLLABLE_CD` is the path of `SyllableDesktop-0.6.7.i586.iso`. It makes a copy of the CD with `init` also at `/system/programs/init` and checks the boot up to the installer.
- `disk_boot_test` exists when `SYLLABLE_DISK` is the path of a disk image with an installed system. It checks the boot from our `afs` up to the log-in window.

The disk image is made once, by hand: a 2 GB raw image with one partition of type `2a`; boot the released CD with it in QEMU and run the installer (answer `n` to partitioning, choose partition `a`, install GRUB with `m`, then leave to the shell). In that shell, before `reboot`:

```
mkdir /inst/system/programs
cp /inst/system/bin/init /inst/system/programs/init
mkdir /inst/system/index/framework
ln -s ../lib /inst/system/index/framework/libraries
sync
```

The log-in is user "Privileged" with password `root`.

Code that reached the saved registers or a further argument through the address of a function argument is rewritten, because GCC 16 drops such accesses. The system call entry code in `syscall.s` now passes a pointer to the register frame, and the `open()` family uses `va_arg`. A process started inside the kernel with `Fork()` runs a function of its own, because it has a new stack without the caller's local variables.

Run the tests with `ctest -j8`: they can run side by side, and a QEMU test ends when the last line it waits for shows (`kernel/tests/run_qemu.sh`). All eight take about 3 minutes, against 13.5 one after another with fixed times.

Debugging tools, in `tools/`:

- `guest-run.sh SCRIPT [FILE...]` runs a shell script inside Syllable in QEMU, with the kernel and drivers of the build tree, and prints its output. `-g` waits for gdb.
- `decode-fault.sh LOG` prints the faults in a kernel log, with kernel addresses as function names. An address that it cannot name lies in a driver: the list of areas in the fault report shows which (`ro_<driver>`), and an address in no area is in a driver that was unloaded.

Faults that the parallel runs and a reboot from a test script brought out, each fixed:

- the kernel freed the list of disabled devices when it saved its configuration at shutdown, but left the list in use; a driver loaded during shutdown then faulted in `load_device()` or `disable_device_on_bus()`;
- the USB bus manager let a driver be deregistered, and its module unloaded, while the hub thread was inside the driver's probe function. This stopped the boot with all hardware when the timing shifted. The list of USB drivers now has a lock that is held during the probe. The same change ends the "invalid semaphore id" error in the log: the driver's lock was deleted before its last use;
- `readv()` on a device whose driver has only `read()` failed, as `writev()` did (not tested, see open-items.md);
- `sigsuspend()` put the old signal mask back before the signal was delivered, so a signal that the program had blocked, and waited for, stayed pending. A handler now runs with the mask given to `sigsuspend()` and returns to the old one;
- `signal()`, the obsolete call, always failed: it handed kernel memory to a function that accepts only user memory. Setting an action is now one internal function, `do_sigaction()`;
- the return from a signal handler took the segment registers and all processor flags from the frame, which the program can write. It now takes only the flags a program may change;
- a memory fault that the program handles itself no longer writes the fault report to the kernel log;
- `execve()` reset every signal to its default action and emptied the signal mask. Ignored signals now stay ignored, and the mask and pending signals are kept, as POSIX has it (`nohup` depends on the first);
- `suspend()` looked for a pending signal before it locked the scheduler, so a signal sent in between woke a thread that was not yet waiting, which then slept on;
- a fault whose signal the program blocked or ignored returned to the faulting instruction, for ever. The signal now gets its default action (`force_signal()`);
- `kill( -1 )` signalled process group 1. It now reaches every process but init, the kernel's and the caller's own;
- a based open on a descriptor that is not open returned `EMFILE`; it is `EBADF` now;
- the printer driver kept the node of every port in the first port's slot (not testable in QEMU as set up).

`ctest` always runs three tests: a behaviour test for the kernel's `lib/` code and `timecalc.c` (`kernel/tests/lib_test.c`), a test for the afs float and double key comparison (`fs/afs/tests/keycmp_test.c`), and the QEMU boot test, which checks the serial log (`kernel/tests/boot_test.cmake`).

Drivers need no custom compiler. The old Syllable GCC option `-kernel` meant `-D__KERNEL__ -shared -nostdlib -lkernel` plus the static libgcc. The CMake target `kernel_module` carries the same settings, with `--hash-style=sysv` because the kernel's loader reads `.hash` only, and `-Bsymbolic --no-undefined` as the old compiler passed them. Drivers are passed to QEMU as multiboot modules: `-initrd "file /system/drivers/..."`. The file's own path must not contain `/drivers/`.

`kernel.so` is linked with `-z noseparate-code`. Without it the linker adds a segment with a load address below 1 MB, and QEMU's loader then overwrites the BIOS ROM, which breaks real-mode BIOS calls.

The kernel and drivers are built with `-mgeneral-regs-only`, which the original build did not have: kernel code does not use the FPU. Code that used floating point is rewritten with integers (`timecalc.c`, the afs key comparison). Only `fs/bfs`, which is not built, still contains `float` and `double`.

Serial log: boot with `-append "debug_port=1 debug_baudrate=115200 debug_plaintext=true"`; the kernel's default debug port is COM2.

Behaviour changes so far, each a bug fix approved by the owner: `get_system_info` returns 0 to in-kernel callers; `%ld` prints negative values; `SecToClock()` uses integer arithmetic and no longer returns a time one second late; afs compares float and double keys as integers, so equal infinities are equal and NaN keys have a fixed position; the pci driver reports telephony devices as `DEVICE_UNKNOWN` instead of an undefined value.

Approved 2026-12-06, from group 2 of milestone 1b: the acpi driver read a one-byte PCI register into a `u8` through a function that takes a `u32` pointer, and the variable is now a `u32`; `tulip_interrupt()` returns 0 where it returned no value; an rtl8139 error message lost a `%4.4x` that had no argument; `speedo_close()` in eepro100 released interrupt handle 0 and now releases the card's own handle; the OHCI probe no longer claims a controller that failed to start; `get_processor_acpi_id()` is a real kernel function, declared in `<kernel/smp.h>`, instead of a static inline in a private header.

Approved 2026-12-06: a path that ends in a slash, such as `/system/fonts/`, opens again. A change from 2010 in the head made the lookup search for the last name inside itself; the released kernel does not have that fault. The lookup is fixed, and the 2010 change is not reverted. One visible effect: the desktop calls `unlink("/home/root/Desktop/")` at log-in, which now fails with `EISDIR` and a kernel log line from afs; the released kernel fails that call without the line.

Also approved 2026-12-06: `handle_signals()` accepts `NULL` from a kernel thread (the swap daemon), which before read a register frame that did not exist.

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

## Milestone 1b: the remaining kernel drivers

Starts when step 7 works. Until a driver is rebuilt, the image uses the released binary. The tree has about 100 driver and file system directories under `system/sys/kernel`; five are done.

Method, one driver per commit: add a `CMakeLists.txt` with `add_kernel_module`, fix the build errors properly, add the driver to `REBUILT_DRIVERS` in the top `CMakeLists.txt`, and run the two release boot tests. Those tests pass every listed driver as a boot module, and the kernel then uses it in place of the released file of the same path, so the images need no change. `--no-undefined` checks every driver's kernel symbols at link time. A driver counts as tested only when QEMU emulates its hardware and the boot log shows it working; the others are marked "builds, untested".

A boot module under `dev/` is initialised early and unloaded again if nothing uses it, which the released system never does to these drivers. That found a fault in `random`: its `device_uninit()` deleted the wrong device node.

**Progress, 2026-12-06.** Group 1 is done. In both boot tests: `fs/iso9660`, `fs/ramfs`, `fs/tmpfs`, `ps2`, `misc/serial`, `misc/random`, `misc/devices`, `disk/bios`, `graphics/vmware`. Builds, untested, because the release does not install them (`ps2` replaced both): `keyboard` (`keybd`) and `misc/ps2aux`.

Group 2 builds. In both boot tests as boot modules: `bus/acpi`, `bus/usb`, `bus/scsi`, `fs/ext2`, `fs/fatfs`. The released `acpi` is no longer used. The three C++ files of `fs/fatfs` (`textencoding/`) are now C files (owner's decision, 2026-12-06); they used no C++ features beyond default arguments.

The kernel stops a boot module under `dev/` and starts it again when it finds the file on the disk, unless it is a bus manager. The kernel calls the driver's `device_release()` for each claimed device, then `device_uninit()`. Nine group 2 drivers had no `device_release()`, or an incomplete stop, and the USB controller drivers ended the second start in page faults. Each now releases what it took (owner's decision, 2026-12-06): `hcd/usb_uhci`, `usb_ohci`, `usb_ehci`, `net/rtl8139`, `ne2000`, `pcnet32`, `eepro100`, `tulip`, `sound/es1370`. The released kernel stops a driver the same way when its file on the disk changes. **Changed in milestone 2:** the second start loaded the file from the disk, which in our tests is the released driver, not ours. The kernel now keeps a boot module; see "Terminals and the serial console" below.

A third optional test, `disk_hardware_test`, boots the disk image with the USB, network and sound hardware added to QEMU and all group 2 drivers as boot modules. It checks that each driver finds its device, and that the stop and second start leave no fault. In it: `cpu/acpi`, `hcd/usb_uhci`, `usb_ohci`, `usb_ehci`, `input/usb_hid`, `disk/usb`, `net/rtl8139`, `ne2000`, `pcnet32`, `eepro100`, `tulip`, `sound/es1370`, `audio/hda`. No sound or USB disk access is tested; for network traffic see `network_test` below. Builds, untested: `input/usb_mouse` (not in the release), and `fs/ext2` and `fs/fatfs` beyond loading, because no volume of either was mounted.

Before these changes, the same drivers were also copied onto a copy of the disk image and booted from there; the serial log matched the log of the released drivers line for line, apart from addresses and timing.

With a network card that the image was not installed with, the boot script does not reach its last line, so `disk_hardware_test` does not check that line. The script runs `/Applications/Preferences/Network --detect`, which opens a "configuration has changed" dialog and waits for a click; DHCP starts only after it. A packet capture showed that the card sends nothing until the dialog is closed; after that the released `rtl8139` completes a DHCP exchange.

**Test hook (owner's decision, 2026-12-06).** To run commands in the guest without the dialog or the mouse, the disk image's `/system/init.sh` is changed once: in place of its two network lines it mounts a CD in the second ATA drive (`/dev/disk/ata/cdb/raw`) on `/test` and, if that holds a `test.sh`, runs it with the output sent to `/dev/misc/com/1`; otherwise it does what it did before. The original is kept on the image as `/system/init.sh.orig`. The hook retries the open of the port, because the appserver opens it for a moment to look for a serial mouse and the driver allows one open at a time. The change is made from the shell of the release CD (press `q` in the installer, mount the partition with `mount -t afs`). A test that uses the hook boots with `debug_port=2`, because the kernel log on the first serial port would keep IRQ 4 from the serial driver; the kernel log then goes to the second port.
A fourth optional test, `network_test`, uses the hook: `kernel/tests/network_test.sh` gives each of the five cards in turn a fixed address and pings QEMU's gateway. It uses fixed addresses because the released `dhcpc` can run only once (it binds port 68). With our drivers all five get replies: `rtl8139`, `ne2000`, `pcnet32`, `eepro100` and `tulip`. `tulip` got none ("Tx hung"), with the released driver too, until 2026-12-06: the driver did not enable PCI bus mastering, which a PC BIOS does for it and QEMU's direct kernel boot does not. Sound output, USB disk access and ext2 or FAT mounts can be tested the same way and are not yet.

Group 3 builds except `fs/bfs`, which is C++ (it needs the standard `<new>` header) and compares `float` and `double` keys. It is deferred until after milestone 1 and stays the released binary until then (owner's decision, 2026-12-06); the kernel and its modules are C only and use no FPU (owner's decision, 2026-12-06), so building it would mean a conversion to C with integer key comparison. It is not wanted for now. In all the boot tests as boot modules, which shows that they load, start and stop, and nothing more: `misc/apm`, `misc/battery`, `net/tun`, `misc/lp_printer`, `misc/usb_printer`, `fs/ntfs`. Builds, untested, because the release does not install them: `disk/ram`, `fs/nfs`. `fs/nfs` no longer needs its own `memcpy` and `strcpy` (`gcc34_memcpy.c`, not built). Left as warnings: about 35 pointer signedness warnings in `fs/ntfs`.

Faults found by group 3, each fixed:

- `misc/battery` and `cpu/acpi`, when the machine has no such device, failed their start but stayed registered with the ACPI bus, which then held a pointer into an unloaded driver. With no battery in QEMU, the next driver to leave the bus caused a page fault. Both now leave the bus before they fail.
- `misc/lp_printer` (`device_init`) and `misc/usb_printer` (`ioctl`) returned an uninitialised value on success; both now return 0.

Group 4 builds and links: all 43 drivers (13 graphics, 10 network, 9 sound, 2 audio, `bus/agp`, the 4 `hcd/agp_gart` drivers with their shared `generic.c`, `hcd/usb_uhci_old`, `disk/ata`, `misc/cpia`, `misc/w8378x`). None is a boot module and none is tested, because QEMU has none of the hardware. Where two drivers have the same file name, the second is built in a subdirectory of `modules/` (`audio/vt82xx`, `sound/vt82xx`, `sound/trident`, `graphics/trident`, `graphics/nvidia`, `net/via`, `disk/ata`, `old/usb_uhci`). Most needed only missing includes. More than that:

- `sound/maestro` freed its sample buffer with `free_pages()`, which the kernel does not have, so the released driver cannot have loaded. It now keeps the pointer from `kmalloc()` and frees that.
- `misc/cpia` and `hcd/usb_uhci_old` were written for an older driver interface. `cpia` now registers its device, uses the current `ioctl` signature and atomic type, and measures its timeout with an integer in place of a `double`. `usb_uhci_old` needed only current header names.
- `disk/ata`: the open counter is now an `atomic_t`, as its `atomic_add()` calls need.
- `kernel/linux_compat.h` includes `kernel/string.h`, which it uses.

Noted, not changed: `lp_printer` stores the device node of the second port in the entry of the first (`lp_table[0]`).

Order:

1. **What the QEMU boot loads.** Read the list from the step 7 boot log. Expected: `fs/iso9660`, `fs/ramfs`, `fs/tmpfs`, `keyboard`, `ps2`, `misc/ps2aux`, `misc/serial`, `misc/random`, `misc/devices`, `disk/bios`, `graphics/vmware`.
2. **Other hardware QEMU emulates.** `bus/acpi`, `cpu/acpi`, `bus/usb`, `hcd/usb_uhci`, `usb_ohci`, `usb_ehci`, `input/usb_hid`, `usb_mouse`, `disk/usb`, `bus/scsi`, `net/rtl8139`, `ne2000`, `pcnet32`, `eepro100`, `tulip`, `sound/es1370`, `audio/hda`, `fs/fatfs`, `fs/ext2`.
3. **Software-only modules.** `net/tun`, `disk/ram`, `fs/nfs`, `fs/ntfs`, `fs/bfs`, `misc/apm`, `misc/battery`, `misc/lp_printer`, `misc/usb_printer`.
4. **Hardware QEMU does not emulate.** The remaining graphics, network, sound and audio drivers, `bus/agp`, `hcd/agp_gart`, `hcd/usb_uhci_old`, `disk/ata` (superseded by `bus/ata`), `misc/cpia`, `misc/w8378x`. Build and link only.

All drivers are kept and compiled, and the ones that can be tested are tested (owner's decision, 2026-12-06). None is dropped for being old.

The kernel and its modules use no `float` or `double`. `misc/cpia` had one `double`, now an integer; `net/3c59x` and `fs/ntfs` turned out to have the words only in comments; `fs/bfs` is set aside.

The old Makefiles of the drivers and file systems that CMake builds are removed (2026-12-06), with the Makefiles that only recursed into them. Also removed from `system/sys/kernel`, as leftovers that nothing builds or reads (owner's decision, 2026-12-06): the Makefiles of the kernel proper, `kernel/bintohex.c` (replaced by `bintohex.cmake`), the `.cvsignore` files, two BeOS-style `install.sh` scripts, sources that neither the old nor the new build compiled (`kernel/isa_io.c`, `fs/nfs/gcc34_memcpy.c`, `bus/pci/pci_irq_router.c`, the four `.c` files of `bus/acpi/sleep`), and headers that nothing includes (`kernel/inc/cputable.h`, `sound/es1371/es1371.h`, three in `fs/fatfs/inc`). Removed too: `boot` (the old DOS-hosted second-stage loader; the system boots through GRUB or as a multiboot kernel) and the user programs that sat in the kernel tree (`misc/cpia/lib`, `misc/cpia/fridgecam`, `misc/w8378x/drivertest`). Git history keeps all of it. Kept, not built: `fs/bfs` and the Doxygen sources in `kernel`. The image still uses released binaries for every driver that is not a boot module in the tests.

**Done when:** every driver that is kept builds with CMake, and the old driver Makefiles are removed. **Done 2026-12-06**, with `fs/bfs` set aside.

The test images are left as they are (owner's decision, 2026-12-06): our drivers reach a disk when we build the full image ourselves, in milestone 2, and are tested from the disk then. Until then the 48 drivers that are built and are not boot modules stay untested. What to do with `fs/bfs` is discussed after the rest of the image compiles.

## Flags and checks

Compiler flags that cover for code problems are removed and the code is fixed (see [development-practice.md](development-practice.md), rule 4). Three checks support that:

1. **Aliasing.** The kernel and drivers keep `-fno-strict-aliasing` (owner's decision, 2026-12-05), so no aliasing audit is part of this milestone. Removing the flag is planned for later, after the system boots and has tests. The method is to compare each file's object code with and without the flag, review the files that differ, and build with the strictest `-Wstrict-aliasing` level. `-Wcast-align` stays on, because misaligned access matters for the later 64-bit port.
2. **UBSan debug build, after step 5.** A separate kernel build with `-fsanitize=undefined` and a small handler file (about 200–300 lines) that prints file and line to the serial log. CI boots it. The normal kernel is not affected.
3. **Host-side sanitizer tests, as we touch the code.** Self-contained kernel pieces (string functions, `vsprintf`, `qsort`) are also compiled as ordinary Linux test programs and run under clang's address, undefined-behaviour and type sanitizers.

KASAN is out of scope for this milestone.

## Userland in this milestone

Milestone 1 does not rebuild the userland (glibc, appserver, libsyllable, apps). It uses the binaries from the released image, because rebuilding them needs the glibc port, which exists only as Builder patches. The released image is still listed on the Syllable site (`SyllableDesktop-0.6.7-1.i586.iso.7z`, 93 MB, hosted on SourceForge); the download link has not been tested.

Rebuilding the userland is milestone 2. The C library is musl (owner's decision, 2026-12-06):

- our own fork of musl, started from upstream master and kept in sync with it: `github.com/mcirsta/musl`, checked out at `~/musl` in WSL beside `~/syllable`. Its `master` branch is upstream's (`upstream` remote, `git.musl-libc.org`; started at `7813e911`, after 1.2.6) and carries no changes of ours; the work is on the `syllable` branch, which is the default;
- one kernel interface (owner's decision, 2026-12-06): Linux's i386 system call numbers, calling convention and semantics for everything Linux has, so musl runs on it almost unchanged;
- Syllable's own calls that Linux has no equivalent for (message ports, areas, file-system indexes and the like) are kernel calls in the same table, at numbers Linux does not use, with the semantics they have today;
- the C functions for those calls live in the musl fork (`src/syllable/` and its headers), each one the bare system call. No wrapper library and no translation layer;
- threads are created through musl (pthreads), and shared libraries are loaded by musl's loader, not the kernel. libsyllable and the appserver are changed to match;
- the old native interface stays only while the tests need the released userland, and is removed once our own userland boots. The glibc 2.7 port in `system/apps/utils/Builder/packages/Syllable/glibc-2.7` is reference for how the old calls behave;
- where musl needs something the kernel lacks (thread-local storage, thread primitives), the kernel gains proper support for it; no hacks or workarounds in the library;
- a custom allocator when a program needs one, not before.

State on 2026-12-06: static programs linked against our unchanged musl run on Syllable (`hello_test`; `bash_test`; `pty_test`; `poll_test`; `memory_test`; `threads_test`; `image_test`; `dynamic_test`, the one that is not static; `files_test` for memory, files and directories; `processes_test` for `fork`, `execve`, waiting and pipes, including starting a program of the released system; `signals_test` for handlers, the signal mask, `sigsuspend`, a caught memory fault, an alternate stack, a child ended by a signal and what `execve` keeps).

- **Building musl** on the build host: in an empty directory, `~/musl/configure CC="gcc -m32" AR=ar RANLIB=ranlib --target=i386 --prefix=$HOME/musl-i386 --syslibdir=$HOME/musl-i386/lib`, then `make` and `make install`. That installs the static library and `libc.so`, which is also the loader. Give the kernel build `-DMUSL_PREFIX=$HOME/musl-i386` to get these tests. A new one is `kernel/tests/NAME.c`, `NAME_test.sh` (runs in the guest), `NAME_test.expect` (the output wanted) and `add_musl_test(NAME)` in `CMakeLists.txt`.
- **Load address.** User programs live at 0x80000000 and above. A program linked at a fixed address needs `-Wl,-Ttext-segment=0x80000000`.
- **Which calls a program gets** is decided in `sys_execve()` from how the file is linked: `ET_EXEC`, or `ET_DYN` with its first segment at address 0 (a position-independent program), gets the Linux-shaped calls (`kernel/linux_calls.c`). Released programs are `ET_DYN` linked at 0x80000000. The rule goes away with the old interface (open item 17).
- **Calls so far:** `fork`, `read`, `write`, `open`, `close`, `unlink`, `execve`, `getpid`, `pipe`, `brk`, `ioctl`, `dup2`, `getppid`, `munmap`, `wait4`, `kill`, `tkill`, `gettid`, `sigreturn`, `rt_sigreturn`, `rt_sigaction`, `rt_sigprocmask`, `rt_sigpending`, `rt_sigsuspend`, `_llseek`, `readv`, `writev`, `mmap2`, `getdents64`, `fcntl64`, `set_thread_area`, `exit_group`, `set_tid_address`, `sigaltstack`, `openat`, `statx`, and those that bash needed: the user and group ids, process groups and sessions, `chdir`, `fchdir`, `getcwd`, `mkdir`, `rmdir`, `rename`, `symlink`, `readlink`, `chmod`, `chown`, `access`, `faccessat2`, `umask`, `dup`, `truncate`, `fsync`, `sync`, `uname`, `pause`, `getrusage`, `prlimit64`, `clock_gettime64`, `clock_getres_time64`, `clock_nanosleep_time64`, `socket`. A call that is missing is named in the kernel log, and so is a case of a call that is not implemented.
- **What is translated.** Error numbers are the same as Linux's. The `open` flags are not (`O_DIRECTORY`, `O_NOFOLLOW`, `O_DIRECT`, `O_CLOEXEC`), and neither are the file information and directory entry structures; `linux_calls.c` converts them. This goes away with the old interface, when the kernel's own values become Linux's.
- **Loading.** A Linux program is mapped by its program headers (`kernel/linux_exec.c`); the section-based loader of `kernel/elf.c` is for the programs of the old interface only.

What is missing, partial or untested is in [open-items.md](open-items.md), each item with the step that closes it or waiting for a decision.

New programs get the signal frames of Linux for i386 (`add_linux_sig_frame()` in `kernel/psignals.c`) and return through the C library's restorer. Each existing call that enters the new table must be checked against Linux's structure layouts, flag values, `ioctl` numbers and error numbers.

Considered and not chosen: reviving the glibc port (a 2007 release; the add-on mechanism it uses is gone from current glibc), mlibc (easier to port, but partly C++, young, and unstable for out-of-tree ports), newlib and LLVM libc.

## Open risks

- **ABI match.** Our kernel must accept the released drivers and userland unchanged: same exported symbols, same structure layouts, same syscall numbers. The repository head is slightly newer than the 0.6.7 release, so a mismatch is possible. If one appears, check out the commit the release was built from.
- **Released userland on a new kernel build.** A different compiler can expose latent bugs (undefined behaviour, inline assembly). Fix these in the kernel without changing behaviour, and record each one.
- **GRUB.** The released CD boots through GRUB legacy. We keep that for step 7 and do not rebuild GRUB.

## After milestone 1

Record the baseline numbers from [lightweight-policy.md](lightweight-policy.md) into `docs/budgets.md`. The Builder is removed (2026-12-06): its programs, settings, profiles, distributions and the generic and older package recipes, 2,727 files, with the only REBOL scripts in the build tooling. Kept, by the owner's decision: `system/apps/utils/Builder/packages/Syllable`, the recipes and patches of the newest Syllable ports (glibc 2.7, GCC 4.1.2 and 4.2.3, binutils 2.22 and about 200 more), as the reference for milestone 2. The older ports (glibc 2.1.2 and 2.4, earlier GCC and binutils) are in git history only. Not touched: the Perl files inside imported source trees (`coreutils`, `glibc`, `tar`, `fileutils`), the Ruby installer in `system/build-tools/scripts/install`, the REBOL programs `Packager` and `pkgmanager`, and the old image scripts in `system/build-tools`.

**Serial console shell (planned for milestone 2, owner's decision, 2026-12-06).** A shell on a serial port, started by our own start-up script, so that tests type commands and read the answers over QEMU's serial connection. It replaces the test hook above, which needs a changed released image and one boot per script. The shell is bash, built static against our musl (owner's decision, 2026-12-06; dash, mksh, oksh, BusyBox and toybox were the other candidates).

**bash (2026-12-06).** bash 5.3 with its 20 official patches, unchanged, runs scripts on Syllable (`bash_test`). `tools/fetch-bash.sh DIR` fetches and checks the source; `-DSYLLABLE_BASH_SOURCE=DIR/bash-5.3` adds it to the build, about 40 seconds. Two variants, chosen with `-DSYLLABLE_BASH_FULL`:

| Variant | Size, stripped | What it has |
|---|---|---|
| trimmed (default, `OFF`) | 1,101,272 bytes | the language: arrays, `[[ ]]` with regular expressions, `(( ))`, brace expansion, extended patterns, case modification, job control, process substitution, aliases, the directory stack, `time`, `select` |
| full (`ON`) | 1,612,792 bytes | also line editing and history, programmable completion, translations, the help texts, coprocesses, the restricted shell, and the rest of what bash's configure enables |

The trimmed one is 511,520 bytes smaller, 32%. Both pass `bash_test`. Process substitution does not work: item 31 in [open-items.md](open-items.md).

**Terminals and the serial console (2026-12-06).** The trimmed bash runs on the first serial port as on a terminal: prompt, echo, the erase key, Ctrl-C, Ctrl-Z and jobs, `/dev/tty`. `serial_test` types at it through QEMU (`kernel/tests/serial_talk.sh`).

- **One terminal layer (owner's decision, 2026-12-06).** What makes a terminal was inside the pseudo terminal file system. It is now `kernel/tty.c` (`kernel/tty.h`): the input queue with line editing and echo, the conversion of output, the signals of the interrupt keys, the modes, the window size, the foreground process group, the controlling terminal. A device gives it input with `tty_input()` and takes output through a callback. `vfs/pty.c` and the serial driver both use it. `pty_test` drives a pseudo terminal from both ends and was written before the move; the terminal program of the release still runs a shell.
- **The serial ports** start with editing, echo and signals off, as before, so the serial mouse driver and the test hook see the same bytes. A program that wants a terminal sets the modes; `console TERMINAL PROGRAM` (`kernel/tests/console.c`) does that as a login would and is how the test starts bash. The driver now programs speed, character size, stop bits and parity from the modes, and a port can be opened more than once.
- **Linux numbers.** `TCGETS`, `TCSETS`, `TCSETSW`, `TCSETSF`, `TIOCSCTTY` and `TCFLSH` are new; the structure of the modes was already Linux's.
- **Bugs fixed on the way:** the default window size had rows and columns swapped; `select` for writing looked at the wrong buffer on both ends of a pty; a canonical read returned several lines; the suspend key sent `SIGSTOP`, not `SIGTSTP`; a signal sent to a stopped program was not handled when the program was continued; setting the speed of a serial port always failed.
- **Boot modules are kept.** The kernel loaded every unused boot module a second time from the disk at the first look into `/dev`. In the tests that boot the installed disk this replaced our drivers by the released ones: `misc/serial`, `ps2`, `random`, `devices`, `disk/bios`, `net/tun`, `acpi_cpu`, `apm`, `input/usb_hid`, `disk/usb`, and in `network_test` the five network card drivers. The kernel now remembers the file and keeps what is loaded; all tests pass with our drivers. A driver whose file changes later is still loaded again.

What is left is in [open-items.md](open-items.md), items 41 to 52.

**`select` and `poll` (2026-12-06).** New programs have `select`, `pselect6`, `poll` and `ppoll` (Linux numbers 142, 168, 308, 309, and 413 and 414 with 64-bit time). They share one wait with the `select` of the old interface (`wait_for_select_requests()` in `vfs/vfs.c`). A wait that a signal ends is not started again, as on Linux. `poll_test` runs them on a pipe and a pseudo terminal, with time limits and with a signal mask. The full bash now edits lines on the serial port: `serial_test` in a build with `-DSYLLABLE_BASH_FULL=ON` moves in the line and recalls the line before.

- **Bug fixed on the way:** the old `select` with a count above 1024 wrote past its arrays on the kernel stack; the count is now limited.

What is left: items 53 and 54.

**Memory by address (2026-12-07).** A memory area has one protection and one id, and the calls of the old interface work on whole areas. Linux programs map, unmap and protect any range of pages. The kernel now cuts an area in two where such a call changes only a part of it (`split_area_at()` in `kernel/areas.c`); the page tables are not touched by a cut. On that: `munmap` of any range, `mprotect` (new in the table, number 125) and `mmap2` with `MAP_FIXED`. The line that every new program left in the kernel log is gone. `memory_test` covers them, also across `fork`. The old interface is unchanged.

- **Memory given to the kernel may lie in several areas** (`verify_mem_area()`), which a cut makes common.
- **Bug fixed on the way:** memory that was unmapped stayed readable, as zeroes, when another area used the same page table, in the old interface too. The freed entries are now empty and the address faults.

What is left: items 4 and 55 to 58.

**Threads (2026-12-07).** The kernel always had threads that share a process (`spawn_thread`); musl asks for them the Linux way. New in the table: `clone` (120) for a thread, `exit` (1) for the end of one thread, `futex` (240, and 422 with 64-bit time), `nanosleep` (162) and `clock_nanosleep` (267). `threads_test` runs musl's threads on them: locks, conditions, semaphores, thread-local variables, signals.

- **`clone`** (`clone_thread()` in `kernel/threads.c`) starts a thread that goes on where its maker is, with the same registers, on the stack and with the thread-local storage it was given. Like the threads of `spawn_thread` it is a child of the init thread, which takes it away when it has ended, so `wait4` never sees it.
- **`futex`** (`kernel/futex.c`): a thread sleeps on a word of memory until another wakes it. The word a thread named with `set_tid_address` or `clone` is cleared and woken when the thread ends, which is how `pthread_join` works.
- **The first thread is the process** for its parent and for `getpid`. When it ends before the others it now waits in `exit` until they are gone.
- **One end for all threads.** `exit_group`, or a signal that ends one thread, ends every thread, and the parent is told that code or signal, whichever thread it came from.
- **Signal actions** are kept per thread; a Linux program's are copied to its other threads when one is set.

What is left: items 6, 8, 11 to 13, 59 and 60.

**Mapped files (2026-12-07).** `mmap2` maps a regular file into memory, privately: the pages come from the file when they are first used, and what the program writes stays its own. It uses what the kernel already had for loading programs (`map_area_to_file()`). An area with a file behind it can now be cut like any other, each part keeping its part of the file. A page that comes from a file gets the protection of its area; before, every such page could be written. `pread64` and `pwrite64` (180, 181) are new in the table. `memory_test` maps the test program itself.

**Dynamic linking (2026-12-08).** The kernel maps a Linux program by its program headers, each segment with `map_memory()` and the protection it asks for, and nothing more: no symbols, no relocation. If the program names an interpreter, the kernel maps that file as well, where there is room, and starts it instead of the program; the start-up stack tells it where the program is (`AT_PHDR`, `AT_PHNUM`, `AT_ENTRY`, `AT_BASE`) and who runs it (`AT_UID` and the like, `AT_SECURE`). The interpreter is musl's loader, which is its `libc.so`: it maps the libraries with `mmap2`, relocates, sets up thread-local storage and runs the constructors. The kernel's own loader of shared libraries is not used for these programs. `tools/musl-gcc-dynamic.specs.in` makes gcc build such programs and shared libraries. `dynamic_test` is a program with a shared library and a second one opened with `dlopen()`, both with thread-local data, with a second thread running meanwhile. It found a fault in `futex_wait()`: a signal that arrived just before a thread went to sleep was left waiting, and the thread slept on. The set-group-id bit of a program gave the group of the file's owner id; fixed in passing. What is left: items 17, 61 and 62.

**The loader in its place, bash both ways (2026-12-08).** The root directory of Syllable is kept by the kernel and holds only directories and links; `/etc` and the like are links into the disk. The tests now make `/lib` such a link, to `/boot/lib`, and put the loader there under its usual name, `/lib/ld-musl-i386.so.1`. bash is built a second time, linked with `libc.so`, and `bash_dynamic_test` runs it on the script of `bash_test`. Sizes, trimmed and stripped: 1.10 MB static; 0.89 MB dynamic, beside a `libc.so` of 0.81 MB that every program shares.

**Position-independent programs (2026-12-08).** Owner's decision: such a program is known by its first segment being linked at address 0, until the old interface is removed and nothing has to be told apart. The kernel maps it where there is room, as it does the interpreter, and gives the adjusted addresses on the start-up stack. Both specs files build them (`-static-pie -fPIE`, or `-pie -fPIE` with the loader). `hello_pie_test` is `hello.c` as a static one, which relocates itself; `dynamic_pie_test` is the program of `dynamic_test` built so.

**An image of our own (2026-12-08).** `image/syllable.iso` in the build tree is a CD with nothing of the released system on it, about 2 MB: `init`, the dynamically linked bash, `libc.so` as `/lib/ld-musl-i386.so.1`, and `hello`. With our kernel and drivers as boot modules it boots to a bash prompt on the first serial port; `image_test` types at it, about 6 seconds in all.

- **`init`** (`system/sys/init/init.c`, owner's decision: a small program of our own, not bash) is what the kernel starts, `/sbin/init`. It links `/sbin`, `/bin`, `/lib` and `/etc` into the boot file system, mounts a file system in memory on `/tmp`, and keeps a login shell running on the console, starting a new one when one ends. Its messages go to the kernel log. Children that lose their parent are collected by the kernel's own first process, as before.
- **`mount`** (21) is new in the table.
- **Bug fixed on the way:** a driver that was given as a boot module could not be used after the root was mounted unless its file was also on the disk (`load_kernel_driver()`); the file system for `/tmp` is such a driver.

- **Layout (owner's decision, 2026-12-08):** where a place has to be chosen, the Linux one is taken, not Syllable's `/system/...`; a full Linux layout is not a goal for now. The kernel tries `/boot/sbin/init` first and then the old place, which the released system still needs.

What is left: items 39, 41 and 63.

**The tests on our own image (2026-12-08).** Ten tests for new programs no longer need the released system: `hello`, `hello_pie`, `files`, `signals`, `pty`, `poll`, `memory`, `threads`, `dynamic` and `dynamic_pie`. Each boots a CD that holds our image, the test's files in `/test`, and a start-up script. They take about 5 seconds each, were 9, and exist in a build without `SYLLABLE_DISK`; they now need bash (`SYLLABLE_BASH_SOURCE`), which runs the script.

- **`init`** runs `/etc/rc` with bash before it starts the shell on the console, if the file is there, and makes a link in the root for every directory of the boot file system, so `/test` needs no line of its own.
- **Still on the released system:** `bash_test`, `bash_dynamic_test`, `serial_test` and `processes_test` (item 41).

**Tools: toybox (2026-12-08).** Owner's decision: the tools for files and text are toybox, not the GNU packages the released Syllable had (BusyBox and the suckless tools were the other candidates). toybox 0.8.15, unchanged, is one program of 130 KB with a link for each of its 46 commands that we build (`tools/toybox.config`); the image is 2.3 MB. `tools/fetch-toybox.sh DIR` fetches and checks the source; `-DSYLLABLE_TOYBOX_SOURCE=DIR/toybox-0.8.15` adds it to the build, and the image and its tests now need it as they need bash.

- **Calls relative to a directory** are what toybox uses throughout: `mkdirat` (296), `fchownat` (298), `unlinkat` (301), `renameat` (302), `symlinkat` (304), `readlinkat` (305), `fchmodat` (306), `faccessat` (307), `utimensat` (320, and 412 with 64-bit time), `renameat2` (353), `fchmodat2` (452), and `faccessat2` now with a directory. The functions of the file system behind them take the directory (`kernel/vfs/vfs.c`); the old calls use the same functions.
- **The bash tests and the terminal test moved to our image.** `bash_test` and `bash_dynamic_test` run the script they always ran, with toybox for its `mkdir`, `rm` and `/bin/echo`. What `serial_test` typed is now typed by `image_test`; `serial_test`, `console.c` and `loader_setup.sh` are gone. Only `processes_test` still boots the released system among the tests for new programs.
- **Bugs fixed on the way:** `ramfs` wrote at the start of a file that was opened for appending; `chmod` lost a reference to the file when it failed.

What is left: items 1, 3, 35, 41, 63 and 65.

**Own kernel headers, access, tmpfs (2026-12-08).** Owner's decision: programs that include `<linux/...>` get our own headers, each holding only what the kernel has, grown with the kernel. They are in `system/sys/kernel/headers`, on the include path of both specs files. The first is `linux/tty.h`, and toybox's `stty` is built with it.

- **`access` answers from the mode and owner of the file**, as on Linux: the real ids, or the ids of file operations with `AT_EACCESS`; the super user may do all but run a file nobody may run. Nothing else in the kernel checks permissions (item 66).
- **`tmpfs` is quiet** unless built with `TFS_DEBUG`, keeps the access time it is given, and is `/tmp` on our image again.
- **`files_test` tries the calls relative to a directory** and `access` directly, with the cases that must fail.
- **A test that proved nothing:** `image_test` looked for `640` and `1000000` after typing `chmod 640` and `touch -d @1000000`, and found them in the echo of the typed line. On `ramfs` both commands failed unnoticed. The check now looks for text that only the answer holds.

What is left: items 1, 3, 41, 63, 65 and 66.

**posix_spawn, system, popen, vfork (2026-12-08).** musl starts programs with `clone( CLONE_VM | CLONE_VFORK | SIGCHLD )`, which the kernel refused. Owner's decision: it makes a copy of the caller, as `fork` does, on the stack that the call names, and the caller sleeps until the new process has started its program or has ended (item 6 has what that leaves out). `vfork` (190) is the same without a stack. `pipe2` (331) and `dup3` (330) came with it, since musl asks for them first. The image has `/bin/sh`, a link to bash, for `system` and `popen`. `spawn_test` tries all of it.

**lchown, times, alarm, setitimer, getitimer (2026-12-08).** `lchown` (198) and `times` (43) are new. `alarm` (27), `setitimer` (104) and `getitimer` (105) are the calls the old interface had, after these fixes: a timer that ran out was freed and then read; taking the first timer off the list lost the rest; the timers of a thread that ended stayed; the timers that count processor time were set by the wall clock, and the profiling one sent `SIGTRAP`; `getitimer` and the old value of `setitimer` gave the time the timer was set to, not what was left. `signals_test` and `files_test` try them. Left: items 67 and 68.

**Random numbers (2026-12-08).** Owner's decision: one generator for the system, the ChaCha20 cipher with a key that is replaced after every request (`kernel/random.c`, about 200 lines, in place of the Mersenne Twister that was seeded with the time). Before each request the key takes in the processor's `RDRAND` where there is one, the times of interrupts, the cycle counter and the clock. From it come `getrandom` (355), `/dev/random`, the new `/dev/urandom`, the 16 bytes a program is started with (`AT_RANDOM`, which musl guards the stack with) and the kernel's `rand()`. `files_test` tries them. Left: item 69.

**CI runs the tests of new programs (2026-12-08).** The workflow builds musl (`tools/build-musl.sh DIR`, at the commit in `tools/musl.rev`), fetches bash and toybox, builds our image and runs the 17 tests that need no released image: all tests of new programs but `processes_test`. The downloads are kept between runs. Left: item 39.

**Turning off and starting again (2026-12-08).** `reboot` (88) of the Linux-shaped calls, for the super user, runs what the old interface always had: the kernel ends every program, writes what is not on disk, unmounts the file systems, and then resets the machine or turns it off through ACPI or APM. toybox gives `poweroff`, `halt` and `reboot`. It found a fault in `tmpfs`: removing a file or directory that was still in use left it locked for good, so the next thread to touch it, here the one unmounting `/tmp`, waited for ever. `image_test` ends with `poweroff -f` and waits for QEMU to end by itself. Left: item 70.

**Sockets (2026-12-08).** The socket calls of Linux i386 (359 to 373: `socket`, `bind`, `connect`, `listen`, `accept4`, the options, the two names, `sendto`, `sendmsg`, `recvfrom`, `recvmsg`, `shutdown`, and `socketpair` which refuses) go to the network code the kernel always had, through wrappers that copy addresses and message headers in and out and take the Linux type flags. `sockets_test` talks TCP and UDP over the loopback address. It found four faults in the old code: the calls that give a socket's address did not set its length, the port of the other end came back in the wrong byte order, and a refused `connect` returned success. Left: item 72.

**The network on our image (2026-12-08).** toybox gives `ifconfig`, `wget`, `nc` and `host`. The `ioctl` calls that set up an interface and the routes take the numbers of Linux. The driver for Ethernet interfaces is now found when it came as a boot module and is not on the disk, as on our image. `internet_test` boots the image with a network card, sets the address with `ifconfig`, reads it back, asks QEMU's name server a question, and fetches a page, by a name from `/etc/hosts`, from a web server that QEMU stands in for. Two faults found: an unknown option on a UDP socket was answered with "not implemented", and a missing interface with "no such file". Left: item 73.

**Netlink (2026-12-08).** Sockets of the family `AF_NETLINK`, protocol `NETLINK_ROUTE`: a thin front, in the kernel, for the interface list and the route table it already had, speaking the messages of Linux. It is there because programs open such a socket themselves: toybox `route`, now on the image, and `getifaddrs` and `if_nameindex` of the C library. Our own headers say what is understood. `MSG_DONTWAIT` works on every kind of socket, and a socket of a family the kernel does not have is refused; it used to become an internet socket. `internet_test` now gives the interface a network too small to hold the web server, and reaches it through a gateway added with `route`. Left: item 74.

**Local sockets (2026-12-08).** Stream sockets of the family `AF_UNIX`, new code in the kernel's socket layer: `socketpair`, and sockets with a name that others connect to. The name is a path or, as in Linux, bytes that are no path. A path is a node of the type socket in the file system, which only says where the socket is; tmpfs can hold one. `SO_PEERCRED` tells who is at the other end. `bind` and `connect` now check the address against the family of the socket, `MSG_NOSIGNAL` keeps `SIGPIPE` away, also for TCP, and the two `ioctl` calls that turn the name of an interface into its number and back are there. `locals_test`. Left: item 75.

**Local datagram sockets (2026-12-08).** `SOCK_DGRAM` in the family `AF_UNIX`: `sendto` and `recvfrom` with the name of the sender, `connect` to set where a socket sends, pairs. The C library uses such a socket to ask for the number or the name of an interface, so `if_nametoindex` and `if_indextoname` work and `route` shows the names. `locals_test`. Left: item 75.

**Open files through local sockets (2026-12-08).** `sendmsg` and `recvmsg` of the Linux-shaped calls pass on what comes along with the data, and a local socket takes open files that way (`SCM_RIGHTS`): the receiver gets a file descriptor of its own for each, also in another process. Files that nobody receives are closed. `locals_test`. Left: item 75.

**Name lookup on the image (2026-12-09).** `init` makes `/run`, in memory, for what the running system writes. The image has `/etc/hosts`, and `/etc/resolv.conf` as a link to `/run/resolv.conf`, the Linux place for the name servers. The C library then looks names up by itself; `internet_test` runs a name server of its own in the guest for that. It showed a fault of the kernel: a packet for the address of one of its own interfaces was sent out through the card, since `send_packet()` compared the destination with the address of the network. It now goes through the loopback interface. Left: items 73 and 76.

**Three waits that never ended (2026-12-10).** Running all tests at once, again and again, showed two tests that sometimes did not finish (items 71 and 76, both closed). Both were threads waiting for each other in code from 2002 and 2003. Setting the address of a network interface kept the list of interfaces locked while it waited for every other user of the interface, and such a user, one sending a packet, needs the list to let go (`set_interface_params()`); it now tries, unlocks the list and tries again. A mount that failed released the file system driver with the inode lock held, while a thread loading or unloading a driver holds the image lock and reads files (`do_mount()`); the driver is now released after the lock. The second one stopped the boot of the released image about once in thirty times. It was found by asking the kernel debugger, through the serial port, for the threads and the semaphores of a boot that had stopped (`ps`, `ls_sem`). On the way: our serial driver could be unloaded while its thread still ran, since a signal ends `sys_wait_for_thread()` early.

**Looking for waits that never end (2026-12-10).** Four things, after the two of the note above. A test that does not finish now asks the kernel debugger, before QEMU is stopped, what every thread waits for and who owns each semaphore (`tests/run_qemu.sh` gives QEMU the serial port of the kernel log on a pair of pipes and types `ps` and `ls_sem`). `tools/repeat-tests.sh RUNS` runs all tests at once again and again and keeps the files of each that failed. The two boots of the installed image end when every expected line is in the log, in whatever order, where `disk_hardware_test` always ran 170 seconds: all tests at once take 90 seconds. The kernel can be built with a lock order checker (`-DSYLLABLE_LOCK_ORDER=ON`, `kernel/lockorder.c`): it remembers in which order locks were taken, by any thread, and reports the first lock that is wanted in an order that closes a circle, with the call paths of both orders, so the two threads need not meet. With the old `do_mount()` put back it reported that fault on every boot; with the kernel as it is, all tests give no report. A search for the other two patterns found nothing more: every wait for a thread to end is repeated after a signal, and no lock is upgraded while others are waited for. A report of the checker fails the test that got it; `tools/check-lock-order.sh` builds the checker kernel in a tree of its own and runs all tests there, and CI does the same in a second job beside the usual one. Left: item 77.

**Read-write locks in the lock order checker (2026-12-10).** The checker now follows the kernel's read-write locks, which only the network code and the resource list use. A lock held for reading and one held for writing are told apart: the network code keeps a read lock on an interface or a route for as long as it uses it and writes only when it can at once, so two readers are a step in a circle only for a lock that some thread waits to write to. Waiting to write to a lock one already reads is checked against every other lock held, which is the fault of the note above. It found two real reversals, both in `set_interface_params()`: it called the routing code (the routing table) and the driver (the ARP table) with the interface list locked for writing, while a thread that looks up a route, and the ARP thread, hold their lock and read the list. Both calls are now made before the list is locked. Reading the reports also showed that a lock upgrade that is only tried fails with `EWOULDBLOCK`, where its three callers tested for `ETIME`: the two of the original code kept their reference to a removed interface or route that was still in use, and the retry added the day before was never taken. All tests give no report on the checker kernel, and pass ten times on the usual one. Left: items 77 and 79.

**Our own system on a disk (2026-12-10).** Decided by the owner: the disk has afs, and it is made in the guest, by the kernel's own code, not by a tool on the build host; ext2 with writing stays possible later. Formatting is the first call that Linux does not have. Decided by the owner: such calls are numbered from 4096, in a table of their own, and the kernel finds the table by the bits of the number from 12 up and the place in it by the 12 below, so the numbers between Linux's and ours cost nothing. `initialize_fs` is 4096; its function is in the musl fork (`src/syllable/initialize_fs.c`, `<syllable/filesystem.h>`), the fork's first commit of its own, and `/sbin/format DEVICE FILESYSTEM NAME` uses it. New programs got `umount2`, and `mount` takes the one flag toybox always sets; toybox gained `mount`, `umount` and `sync`. One fault of the kernel surfaced: after formatting, the afs driver was unloaded although it came as a boot module, and could not be loaded again from a CD that does not hold it. `release_fs()` compared the whole command line of a boot module with the driver's path, which is true for GRUB and not for QEMU, where the name of the file comes first; it now looks for the path in the line, as `init_boot_modules()` does. `own_disk_test` boots the CD with an empty disk and a start-up script that formats the disk, mounts it, copies the system to it and unmounts it; it then starts the system from the disk twice, writes files, a link, a mode and a time the first time and finds them the second time. A second fault showed on the lock order checker, at the first power-off of a system that had written to its disk: `shutdown_vfs()` called `flush_volume_inodes()` and `umount_flush_inode()` without the inode lock, which both expect and let go of around each call of the driver, as `sys_unmount()` has it. The lock was so released without being held and then kept, which the checker reported as an order of locks. Shutdown now takes the lock for the two calls. The checker itself faulted once before that: it followed the frame pointers of the afs driver, which is built without them, to an address at the very end of memory. Its test of the address is right now; call paths through a driver are cut short (item 77). The conversation of `image_talk.sh` with the shell is now a file given to it (`talk_shell.sh` for `image_test`). Left: items 80, 81 and 82.

**Shutting down waits for the processes to end (2026-12-10).** In about one power-off of three of our system on a disk AFS logged "Attempt to unmount AFS filesystem while 1 files are open", and in about one of ten `afs_close()` freed the same memory twice. The program file of a process stays mapped until the process has been waited for (`Thread_Delete()` deletes its memory), and a process whose parent ended first is waited for by the kernel's init thread. `shut_down_system()` sent the kill signals, slept one second and unmounted the file systems, so the init thread could still be closing the program file of a killed shell while the unmount closed the same file by force, or after the unmount had passed that inode. It now waits until only the kernel, the init thread and its own process are left, for at most ten seconds, in place of the one second. In 24 power-offs that took 20 milliseconds or less, and neither fault showed; with every load and release of an AFS inode logged, each one loaded was released. Two attempts before that were wrong and are not in the tree: a change to `put_inode()`, which hid the count and left the double close, and stopping thread 1, which is the thread that does the waiting.

**The build makes the disk image (2026-12-10).** `image/syllable.img` is our own system on an AFS disk, made by the build as `own_disk_test` made it before: `init/make_disk.cmake` boots the CD in QEMU with an empty disk and `init/disk_install.rc` as its start-up script. It is made again when the CD changes, not when the kernel or a driver does: they only run the writing and are not on the disk. `own_disk_test` starts the system from a copy of the image. The comment at the top of `make_disk.cmake` has the QEMU command to start it by hand.

**mkfs.afs and afscp on the build host (2026-12-10).** The afs driver's sources, unchanged, are built a second time with `fs/afs/host/kernel_shim.c`, which gives them the about 45 kernel functions they use (memory, semaphores, the block cache, the inodes in memory, the device as an image file), and linked with our musl into two programs for Linux: `mkfs.afs [-L NAME] [-s SIZE] [-d DIRECTORY] IMAGE` and `afscp IMAGE ls|put|get`. The kernel half and the program half share only `host.h`, with C's own types; the kernel half is one object whose only global names are `afsh_*`. The build now makes `image/syllable.img` with `mkfs.afs -d` in some hundredths of a second, and no longer needs QEMU. Three tests: `afs_host_test` (no QEMU: make, read back, compare, a 3 MB file, a full volume), `own_disk_test` (the system starts from the image the host made, writes, and finds it at the next start) and `disk_install_test` (the system in QEMU formats and fills a disk, and `afscp` on the host must read the same files back). So each side reads what the other wrote. Found on the way: afs mounted read-only still writes (item 83). Left: item 83.

**afs mounted read-only writes nothing (2026-12-10).** Three places of the driver wrote, or failed to let go, on a volume mounted read-only. `afs_write_inode()` returned `-EROFS` before it freed the inode: the kernel logged "PANIC : failed to write inode" for every file that was looked at, the memory stayed, and unmounting found files open. `afs_close()` started a transaction to give back blocks, and `afs_empty_delme_dir()` started one at mount; a transaction that changes nothing still writes the superblock when the journal is flushed. All three now do nothing to the disk on such a volume, and the inode is freed. New programs can ask for it: `mount()` takes `MS_RDONLY`, which is the kernel's `MNTF_READONLY`. `disk_install_test` mounts the disk read-only in the guest, reads it, must fail to write, and the kernel log must be clean; `afs_host_test` lists and reads an image file that cannot be written and compares the image before and after, which is the same driver code. Left: item 83.
