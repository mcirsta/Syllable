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
6. **A test that stops with no fault** is usually threads waiting for each other. `run_qemu.sh` (the tests and `guest-run.sh` use it) then types `ps` and `ls_sem` at the kernel debugger: the end of the kernel log has what each thread waits for and the owner of each semaphore. Find a thread that waits for a semaphore whose owner waits too.
7. **Timing-dependent faults** show only under load: `~/syllable/tools/repeat-tests.sh RUNS` runs all tests at once RUNS times and keeps the files of each that failed in `~/build-kernel/failed`.
8. **Locks taken in two orders:** `~/syllable/tools/check-lock-order.sh` builds a second tree with `-DSYLLABLE_LOCK_ORDER=ON` (`~/build-lockorder`) and runs all tests there; a test that got a report fails, and CI does the same in a second job. In the log a report starts with `Lock order:`. It gives the call paths of both orders; name kernel addresses with `addr2line -f -e kernel/kernel.so`. No meeting of the threads is needed, but each report must be read: the two orders may never meet.

## Facts that save time

- `kerndbg()` output is compiled out unless the target defines `__ENABLE_DEBUG__`; `printk()` always prints.
- The log prefix is `cpu:process::thread`. A fault with `SUPER` is in kernel mode.
- Boot modules under `dev/` are stopped and started again from disk after the root file system is mounted, so every such driver runs `device_uninit()` and `device_init()` twice in the tests.
- A program for the Linux-shaped calls that uses a missing call logs `Unimplemented system call N` (Linux i386 number).
- A bug in Syllable code gets a proper fix, not a test workaround (owner's rule).
