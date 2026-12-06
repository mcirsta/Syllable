# Open items

Everything that is known to be missing, wrong, partial or untested, in one place. Nothing is left only in a commit message, a code comment or a chat.

Rules:

- An item is added in the same commit that leaves the gap, or as soon as the problem is noticed.
- An item leaves the list in one of two ways: it is fixed (remove it in the fixing commit), or the owner decides it will not be fixed (move it to "Decided: not fixed", with the date and the reason).
- "Later" is allowed only with the step that will do it. An item with no step waits under "Needs a decision".
- The list is read through at the start of every step.

Numbers are never reused.

## With the shell on the serial console

- **1. Calls the shell needs.** Not in the table of `kernel/linux_calls.c` yet: directories (`mkdir`, `rmdir`, `rename`, `chdir`, `getcwd`), `dup`, `access`, `readlink`, `chmod`, `umask`, time, `uname`, the user and group ids, process groups and sessions, `nanosleep`, `pause`, `alarm`.
- **2. Terminal `ioctl` numbers are unchecked.** `ioctl` goes to the driver as it is. The serial driver refuses `TIOCGWINSZ`, so musl takes standard output for a file and buffers it whole.
- **3. Calls relative to a directory.** `openat` and `statx` are done. `unlinkat`, `mkdirat`, `renameat`, `readlinkat`, `faccessat`, `fchmodat`, `fchownat`, `linkat`, `symlinkat` and `utimensat` need a starting directory in the VFS functions behind them, as `stat_at()` has.

## Before threads and the dynamic loader

- **4. Memory areas cannot be split.** `mmap2` gives only new memory with no file behind it, at an address the kernel chooses. `munmap` takes only a whole mapping. `mprotect` is not in the table, and the kernel's own changes the whole area. Needed: mapping at a fixed address, mapped files, and changes to a part of a mapping.
- **5. A line in the kernel log for every new program.** musl's allocator asks for a guard page with `MAP_FIXED`, is refused, and carries on; `mmap2` logs each refusal. Goes away with item 4.

## With threads

- **6. `clone` is missing.** Thread creation, and also `posix_spawn`, `system` and `popen` of musl, which use `clone` with `CLONE_VM | CLONE_VFORK`: a new process on the parent's memory until it calls `execve`. The kernel has no process that shares another's memory.
- **7. The process id is the id of the first thread.** `getpid` returns it for any thread. The pointer it uses, `pr_psFirstThread`, is not cleared when that thread ends before the others.
- **8. Signal actions and the alternate stack are per thread.** Actions belong to the process. A signal sent to a process goes to the thread with that id, not to any thread that does not block it.
- **9. `set_tid_address` does not keep the address**, so nothing is cleared and woken when a thread ends.
- **10. `exit`, the call that ends one thread, is not in the table.** Only `exit_group` is.
- **11. Not safe between threads:** `brk`, and `open` with `O_CLOEXEC` (the flag is set after the file is open).
- **12. The `%gs` entry number differs between processors.** The descriptor is one per processor in a shared table. Schedule() reloads `%gs`, so a running thread is correct, but a fixed entry number needs a descriptor table per processor. Tests run on one processor.
- **13. One thread-local storage entry.** `set_thread_area` has a single descriptor; Linux has three.

## With dynamic linking

- **14. Programs are loaded by section headers.** Loading by program headers, and position-independent programs, come with musl's loader.

## With the end of the old interface

- **15. Conversions in `linux_calls.c`:** the `open` flags, the file information and the directory entry structures. They go when the kernel's own values become Linux's.
- **16. The 16 KB thread data block** of the old interface is still set up for new programs.
- **17. Which calls a program gets is decided by its ELF type** (`ET_EXEC`), so static position-independent programs cannot be built yet.
- **18. `sigaltstack` of the old interface still returns `ENOSYS`.** Only new programs have it.

## Needs a decision

Each of these works for what we have run. None has a step yet: fix it, give it a step, or decide against it.

- **19. `siginfo_t` is partial.** It has the signal, its code, the sender of `kill`, the child and its status for `SIGCHLD`, and the address of a memory fault. Missing: the codes of other faults (`FPE_*`, `ILL_*`), which are `SI_KERNEL`; anything for signals 33 to 64. It is kept per signal, not per time the signal was sent (about 512 bytes per thread), so real-time signals are not queued.
- **20. `fcntl64` has no `F_SETOWN`, `F_GETOWN`, `F_SETSIG` or `F_GETSIG`.** The kernel has no owner of a file for signals.
- **21. `wait4` reports only the times of the child**, no other use of resources, and does not add the child's times to the parent's.
- **22. The number of blocks of a file comes from its size.** No file system reports it, so sparse files look full.
- **23. `getdents64` does not give the type of an entry** (`DT_UNKNOWN`). Programs then call `stat` for each entry.
- **24. `statx` gives the device number in the minor field only**, and no creation time.
- **25. System call handlers must not write to their arguments.** They are called with the saved user registers as their arguments, which is why the kernel needs `-fno-optimize-sibling-calls`. The compiler is still free to reuse those slots. A safe entry copies the arguments or passes a pointer to the registers.
- **26. A call that a signal interrupts is restarted when no handler runs**, also when it returned `EINTR` itself. Linux restarts only the calls that ask for it.
- **27. The test for the musl programs cannot expect a fault.** It fails on any fault report in the kernel log, so these are not tested: the default action for a fault whose signal the program blocks or ignores (`force_signal()`), and `kill( -1 )`, which would also end the shell that runs the test.
- **28. `readv` on a device whose driver has only `read`** (the fallback in `kernel/vfs/dev.c`) is not tested: `/dev/zero`, which `files_test` reads, is not such a driver.
- **29. The printer driver's device nodes** (`lp_table[i].pp_nDevNode`) are not tested: QEMU as we start it has no parallel port.
- **30. `-fno-strict-aliasing`** stays on the kernel and drivers. Its removal is described in [milestone-1.md](milestone-1.md), "Flags and checks", with no step.

## Decided: not fixed

Nothing yet.
