# Open items

Everything that is known to be missing, wrong, partial or untested, in one place. Nothing is left only in a commit message, a code comment or a chat.

Rules:

- An item is added in the same commit that leaves the gap, or as soon as the problem is noticed.
- An item leaves the list in one of two ways: it is fixed (remove it in the fixing commit), or the owner decides it will not be fixed (move it to "Decided: not fixed", with the date and the reason).
- "Later" is allowed only with the step that will do it. An item with no step waits under "Needs a decision".
- The list is read through at the start of every step.

Numbers are never reused.

## With the shell on the serial console

- **1. Calls nothing asked for yet.** Still missing: `lchown`, `getrandom`, `times`, `alarm`, `setitimer`. The kernel has no hard links: `link` and `linkat` answer `EPERM`, as Linux does for a file system without them. `copy_file_range` answers `ENOSYS`, and programs then read and write themselves.
- **3. Calls relative to a directory: what is left.** `renameat2` takes no flags (no exchange, no refusal to replace). Times are kept in seconds, so `utimensat` drops the nanoseconds. `files_test` tries the calls and their error paths, on `tmpfs` only; `fchownat` and `utimensat` on a link itself (`AT_SYMLINK_NOFOLLOW`) are untried.

- **41. One test for new programs still runs on the released image:** `processes_test`, which starts a program of the release on purpose; it stays while the old interface does, with the test hook in the changed `init.sh` of the release. `serial_test` is now part of `image_test`.
- **63. Our own image: what it is not yet** (`system/sys/init`, the image rule in `kernel/CMakeLists.txt`). It is a CD, so nothing on it can be changed; only `/tmp` can be written, in memory. It holds `init`, bash, toybox, `libc.so` and `hello`. `/tmp` is a `tmpfs`: a file there is at most 16 MB, and its access time changes only when a program sets it, not when the file is read. `stty` shows an input speed of 0 for the serial port. `ramfs`, which `/tmp` was before, cannot change the mode, owner or times of a file at all; nothing of ours uses it now. `init` puts the shell on the first serial port at 115200 baud and nowhere else, and has no way to shut the system down; the start-up script `/etc/rc` is there only in the tests. What is typed while one shell ends and the next starts is lost. `mount` takes no flags and there is no `umount2`.
- **65. toybox** (`tools/fetch-toybox.sh`, `tools/toybox.config`). 47 commands are built; the rest of its about 200 are left out. Commands that include `<linux/...>` headers get them from our own set (`system/sys/kernel/headers`), which holds only what the kernel has: so far `linux/tty.h`, for `stty`. `ps`, `mount`, `dmesg` and the like wait until the kernel has what they ask for. `tr` and `stty` come from toybox's directory of unfinished commands. toybox is fetched, not kept, as bash is (item 40), and its project publishes no checksums: ours is of the file as first fetched, which guards against a later change only.

## Before threads and the dynamic loader

- **4. Memory by address: what is left.** `mmap2`, `munmap` and `mprotect` work on any range of private memory, with or without a file behind it, and `MAP_FIXED` maps over what is there (`map_memory()`, `unmap_memory()`, `protect_memory()` in `kernel/areas.c`). Not yet: shared memory. A shared mapping is taken only of a file and only for reading, and is then a private one: it does not follow later changes of the file, and `mprotect` can make it writable without the file being written. Reading mapped memory past the end of the file gives zeroes, not `SIGBUS`. An address given without `MAP_FIXED` is ignored; `mremap` and `madvise` are not in the table.
- **55. Not every area can be cut.** A call that changes part of a shared or remapped area, or of one whose pages are locked in memory, fails with `EINVAL` and a line in the kernel log. Areas that were cut are never joined again, so each keeps an area id and a slot. A heap that `mprotect` has cut can no longer grow with `brk`; musl then uses `mmap`.

## With threads

- **6. `vfork` and the `clone` of `posix_spawn` copy the memory.** Owner's decision (2026-12-08): the new process gets a copy of the caller's memory, as after `fork`, and the caller sleeps until it has started a program or has ended (`fork_and_wait()` in `kernel/fork.c`). On Linux the two share the memory until then, so there a parent sees what the child wrote; here it does not, and every spawn pays for a copy of the page tables. Sharing would need a memory context that two processes can hold. The sleeping caller takes no signals, not even a kill. `clone` with any other flags than those of a thread or of `posix_spawn` is still refused, with a line in the kernel log.
- **8. A signal sent to a process goes to its first thread only**, not to any thread that does not block it. The actions of signals are kept per thread and copied to all threads of a Linux program when one is set.
- **11. Not safe between threads:** `brk`, and `open` with `O_CLOEXEC` (the flag is set after the file is open).
- **12. The `%gs` entry number differs between processors.** The descriptor is one per processor in a shared table. Schedule() reloads `%gs`, so a running thread is correct, but a fixed entry number needs a descriptor table per processor. Tests run on one processor.
- **13. One thread-local storage entry.** `set_thread_area` has a single descriptor; Linux has three.

## With dynamic linking

- **61. Dynamic linking: what is left.** A Linux program is mapped by its program headers and may name an interpreter, which the kernel maps too (`kernel/linux_exec.c`); musl's loader does the rest. Our own image has the loader in `/lib`; on the released image, which has no `/lib`, the tests make it a link to `/boot/lib` and copy the loader there on every run (`kernel/tests/loader_setup.sh`, item 41). bash is tested both ways; the other tests are linked statically. The kernel ignores `PT_GNU_STACK`. Not tried: a library that needs further libraries, `RPATH`, the path file `/etc/ld-musl-i386.path`, `dlopen` from several threads at once, a set-user-id program with an interpreter, and the program file or a library being written while it is mapped (item 4: the mapping does not follow the file).
- **62. No `membarrier`.** The call returns `ENOSYS`; musl then sends a signal to each thread, which is what its loader needs when it loads a library with thread-local data while other threads run. `dynamic_test` does that with one other thread.

## With the end of the old interface

- **15. Conversions in `linux_calls.c`:** the `open` flags, the file information and the directory entry structures. They go when the kernel's own values become Linux's.
- **16. The 16 KB thread data block** of the old interface is still set up for new programs.
- **17. Which calls a program gets is decided by how its file is linked** (`load_linux_program()` in `kernel/linux_exec.c`): a Linux program is `ET_EXEC`, or `ET_DYN` with its first segment at address 0; the released programs are `ET_DYN` linked at 0x80000000 (seen in `/bin/ls`, not checked for every released program). The rule, and the fall-back to the loader of `kernel/elf.c`, are to be removed when the old interface goes: every program is then loaded by its program headers.
- **18. `sigaltstack` of the old interface still returns `ENOSYS`.** Only new programs have it.

## Needs a decision

Each of these works for what we have run. None has a step yet: fix it, give it a step, or decide against it.

- **66. The kernel checks no file permissions.** Opening, reading, writing, running, removing and renaming a file never look at its mode or owner, in either interface: any user may do all of it to any file. Only `chmod` and `chown` check who asks. `access` now answers from the mode and owner as Linux does (`check_access()` in `kernel/vfs/vfs.c`), so it can say no to what the kernel would then allow. Enforcing permissions would use that same function in `open`, `exec` and the calls that change a directory; whether and when to do it needs a decision, since the released system has always run without it.
- **19. `siginfo_t` is partial.** It has the signal, its code, the sender of `kill`, the child and its status for `SIGCHLD`, and the address of a memory fault. Missing: the codes of other faults (`FPE_*`, `ILL_*`), which are `SI_KERNEL`; anything for signals 33 to 64. It is kept per signal, not per time the signal was sent (about 512 bytes per thread), so real-time signals are not queued.
- **20. `fcntl64` has no `F_SETOWN`, `F_GETOWN`, `F_SETSIG` or `F_GETSIG`.** The kernel has no owner of a file for signals. `F_SETPIPE_SZ` is missing too: pipes have one size, 4096 bytes.
- **21. `wait4` reports only the times of the child**, no other use of resources, and does not add the child's times to the parent's. So `getrusage( RUSAGE_CHILDREN )` reports zero, and so does the `time` of bash for programs it starts.
- **22. The number of blocks of a file comes from its size.** No file system reports it, so sparse files look full.
- **23. `getdents64` does not give the type of an entry** (`DT_UNKNOWN`). Programs then call `stat` for each entry.
- **24. `statx` gives the device number in the minor field only**, and no creation time.
- **25. System call handlers must not write to their arguments.** They are called with the saved user registers as their arguments, which is why the kernel needs `-fno-optimize-sibling-calls`. The compiler is still free to reuse those slots. A safe entry copies the arguments or passes a pointer to the registers.
- **26. A call that a signal interrupts is restarted when no handler runs**, also when it returned `EINTR` itself. Linux restarts only the calls that ask for it.
- **27. The test for the musl programs cannot expect a fault.** It fails on any fault report in the kernel log, so these are not tested: the default action for a fault whose signal the program blocks or ignores (`force_signal()`), and `kill( -1 )`, which would also end the shell that runs the test.
- **28. `readv` on a device whose driver has only `read`** (the fallback in `kernel/vfs/dev.c`) is not tested: `/dev/zero`, which `files_test` reads, is not such a driver.
- **29. The printer driver's device nodes** (`lp_table[i].pp_nDevNode`) are not tested: QEMU as we start it has no parallel port.
- **30. `-fno-strict-aliasing`** stays on the kernel and drivers. Its removal is described in [milestone-1.md](milestone-1.md), "Flags and checks", with no step.
- **31. No `/dev/fd`.** Process substitution of bash, `<( command )`, opens `/dev/fd/N` and fails. The device file system would need a directory whose entries are the open files of the caller. bash can use named pipes instead, which the kernel has, if it is configured so.
- **32. The kernel keeps no host name.** `uname` always says `localhost`, and there is no `sethostname`.
- **33. No resource limits.** `prlimit64` reports everything as unlimited but the stack, and refuses to set a limit. `ulimit` in bash therefore cannot change anything.
- **34. No network calls for new programs.** `socket` exists only to refuse local sockets, which is how musl learns that there is no name service daemon. The network calls have no step yet.
- **36. Clocks.** The processor-time clock of a process is that of the calling thread. All clocks tick in microseconds.
- **37. Trimmed bash is 1.10 MB**, more than the 700 to 900 KB first estimated. What takes the space has not been looked at (the C library's parts for locales and regular expressions are candidates).
- **38. The programs for musl are built with the host's gcc and a specs file** (`tools/musl-gcc.specs.in`, and `tools/musl-gcc-dynamic.specs.in` for programs with the loader and for shared libraries), which depends on the host having 32-bit gcc libraries. `tools/ssp_nonshared.c` stands in for the small library that a compiler built for musl brings for the stack protector. A cross toolchain of our own is the lasting answer.
- **39. CI does not build musl, bash or toybox**, so it runs none of the tests for new programs. They run on the build host only. All of them but `processes_test` need nothing of the release, so CI could run them once it builds musl and fetches bash and toybox.
- **40. bash is fetched, not kept.** `tools/fetch-bash.sh` downloads the release and its patches and checks them against checksums in the repository. If the GNU server drops a file, the build has no other source.

- **43. What the terminal layer does not do** (`kernel/tty.c`; none of it was in the pty either). No `SIGTTIN` and `SIGTTOU` for a background job that reads or writes. `VMIN` and `VTIME` are not used: a raw read returns as soon as one byte is there. `ISTRIP`, `IXOFF`, `IXANY`, `ECHOE` off, `ECHOK`, `NOFLSH` and `TOSTOP` have no effect. Missing calls: `TIOCGSID`, `TIOCSTI`, `TCSBRK`, `TCXONC`, `TIOCOUTQ`. Output is not queued, so there is nothing to drain or to flush. The input queue is 1024 bytes; in canonical mode a line longer than that blocks the pty master and is cut on a serial port.
- **44. `TCGETA` and its three take the newer structure** (`struct termios`), as `TCGETS` does. On Linux they take the older `struct termio`. Programs of the release use them this way; musl does not use them. Goes with the end of the old interface.
- **45. A device becomes a controlling terminal only by `TIOCSCTTY`**, not by being opened, which POSIX leaves open and the BSDs do too. A pseudo terminal still becomes one when a session leader opens it, as before. Chosen so that the appserver of the release, which opens the serial port without `O_NOCTTY`, does not take it. To be confirmed by the owner.
- **46. "Leader of a session" is tested with `pr_bIsGroupLeader`**, which only `setsid` sets. Nothing clears it.
- **47. The serial driver.** The second port never receives: only IRQ 4 is requested. Output is sent byte by byte with interrupts off, waiting for the port each time, which at low speeds holds the whole machine. No FIFO. Framing, parity and overrun errors and a break are not reported. The modem lines do nothing on their own (no hang-up when the carrier drops, no `CRTSCTS`). Echo is dropped while the stop key holds the output. Opening a port that is the kernel's debug port sets its speed and format.
- **48. A driver sees only the flags a file was opened with.** `O_NONBLOCK` set later with `fcntl` does not reach a device driver, so a read from the serial port still waits.
- **49. `wait4` does not report a child that was continued** (`WCONTINUED`). bash shows a job it continued as stopped until the job ends.
- **50. The tests no longer stop and start a driver.** The kernel used to load every unused boot module a second time from the disk, which ran `device_release()` and `device_uninit()` of each; `disk_hardware_test` checked that this left no fault. With boot modules kept, nothing runs those functions, in the nine drivers that got them in milestone 1 or in the serial driver, whose stop now also ends a thread.
- **51. Only the boot modules are ours in the tests.** A driver that is not in the list of boot modules is still loaded from the disk, which holds the released one.
- **52. The terminal program of the release (`aterm`) crashes when `HOME` is not set.** Seen when it was started from the test hook. Nothing to fix until we build it.
- **53. What `select` and `poll` do not do** (`linux_calls.c`, on the select requests of the file systems). `POLLHUP` and `POLLERR` never come: a pipe whose other end was closed, or a terminal that hung up, is not reported by `poll`, and a file system has no way to say it. `select` does not write back the time that was left, as Linux does. `poll` takes at most 1024 files. No `epoll`. `poll_test` covers pipes and a pseudo terminal, not sockets or the serial port.
- **54. The line-editing bash is not what the tests run.** The default build is the trimmed one. With `-DSYLLABLE_BASH_FULL=ON` `image_test` also tries line editing and history on the serial port; nothing runs that build regularly, and it was last run when the check was still in `serial_test`.
- **56. Protection of memory: gaps.** A page that may not be read is kept in the page table for the kernel only. Nothing tests a program touching such a page itself, or writing to a read-only one: `memory_test` asks the kernel to read and write the pages, because a fault fails a test (item 27). Bringing a page back from swap makes it writable whatever its area says (`swap.c`). `PROT_EXEC` is only stored: the processor mode we use cannot refuse execution.
- **57. `mprotect` of the old interface** still changes the whole area, and after it took away read access the pages never come back: a later access waits for ever (`modify_area_pages()`). Programs of the release keep it as it is; it goes with the end of the old interface.
- **58. Deleting a remapped area leaves its entries in the page table** when another area uses the same table, so the device memory stays readable at that address until something else is mapped there. Seen while reading `do_delete_area()`, not tried.
- **59. Futexes** (`kernel/futex.c`). A futex is known by the process and the address, so it does not work between processes that share memory (there is no shared memory yet). Only `FUTEX_WAIT`, `FUTEX_WAKE` and `FUTEX_REQUEUE`, which is what musl's locks, conditions and semaphores use: no priority inheritance, no robust lists. All waiting threads are on one list that every wake-up walks. The word is read with the scheduler locked just after its page was brought in; a page swapped out in between would fault in the kernel.
- **60. Threads: what is not as on Linux.** A child process belongs to the thread that called `fork`: `wait4` in another thread does not see it, and it goes to the init thread when that thread ends. `fork` does not give the child the signal mask of the parent (musl sets it itself). Not tried: `fork` from a program that has several threads, and more than one processor (item 12).

## Decided: not fixed

- **64. A full Linux layout** (owner, 2026-12-08). Our system has `/sbin`, `/bin`, `/lib` and `/etc` as links into the boot file system on `/boot`, and that is enough. Where a place has to be chosen, the Linux one is taken; the rest is not made like Linux for its own sake: the root file system on `/`, `/usr`, `/var`, `/proc`, and the kernel's own paths for drivers and settings. The kernel's second try for `init`, `/boot/system/programs/init`, goes with the released userland.
