---
name: syllable-debug
description: Debug the Syllable kernel, drivers or a guest program in QEMU - run a script in the guest, decode a kernel fault, find which driver an address is in, attach gdb. Use when a test fails, a boot stalls, or a kernel log shows a fault.
---

# Debugging Syllable in QEMU

Everything runs in Arch WSL (`~/syllable` source, `~/build-kernel` build tree, Ninja). Run commands there by writing a script to `"$TEMP/x.sh"` with a quoted heredoc and `MSYS_NO_PATHCONV=1 WSL_UTF8=1 wsl -d archlinux -- bash -l < "$TEMP/x.sh"`. Backslashes are lost in heredocs: put files that need them in the scratchpad with the Write tool and copy them with `tr -d '\r'`.

## Steps

1. **Reproduce in the guest.** `~/syllable/tools/guest-run.sh [-t SECONDS] SCRIPT [FILE...] [-- QEMU-ARGS]` boots the hooked disk image with the built kernel and drivers, runs SCRIPT with the guest's `sh` (files are in `/test`), prints the guest output and names the directory with `test.out` and `kernel.log`. Extra hardware goes after `--` (see `kernel/tests/disk_boot_test.cmake` for the device arguments).
2. **Read the fault.** `~/syllable/tools/decode-fault.sh LOG` lists page faults, panics, failed assertions and unimplemented system calls, with kernel addresses as function names. Test logs are `~/build-kernel/<test>.log` or `~/build-kernel/<test>/kernel.log`.
3. **Address not named?** It is in a driver. The fault report lists the areas: find the `ro_<driver>` range that holds the address, subtract the start, and look it up in `~/build-kernel/modules/<driver>` with `nm -n` or `objdump -d`. An address in no area means the driver was unloaded while a thread was still in it.
4. **Kernel code around an address:** `objdump -d ~/build-kernel/kernel/kernel.so --start-address=0x... --stop-address=0x...`.
5. **gdb:** `guest-run.sh -g ...` makes QEMU wait; `gdb ~/build-kernel/kernel/kernel.so -ex 'target remote :1234'`.
6. **A boot that stops with no fault** is usually threads waiting for each other. Give QEMU `-chardev socket,id=dbg,path=SOCK,server=on,wait=off,logfile=LOG -serial chardev:dbg` in place of `-serial file:LOG` and type into the socket, a byte at a time: an empty line, then `ps` (what each thread waits for) and `ls_sem` (the owner of each semaphore). `help` lists the rest.
7. **Timing-dependent faults** often show only under load: run `ctest -j8` in `~/build-kernel`, more than once.

## Facts that save time

- `kerndbg()` output is compiled out unless the target defines `__ENABLE_DEBUG__`; `printk()` always prints.
- The log prefix is `cpu:process::thread`. A fault with `SUPER` is in kernel mode.
- Boot modules under `dev/` are stopped and started again from disk after the root file system is mounted, so every such driver runs `device_uninit()` and `device_init()` twice in the tests.
- A program for the Linux-shaped calls that uses a missing call logs `Unimplemented system call N` (Linux i386 number).
- A bug in Syllable code gets a proper fix, not a test workaround (owner's rule).
