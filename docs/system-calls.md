# System calls: three kinds

The kernel has three kinds of system calls. They differ in their numbers,
in where they live and in who uses them. Calls of the same name exist in
more than one kind, so check which kind you are reading.

| Kind | Numbers | Kernel | C library | Used by |
|---|---|---|---|---|
| **Linux's calls** | Linux's i386 numbers, 0 to 4095 | `kernel/linux_calls.c`, table `g_apLinuxCalls` | musl as upstream has it: `<sys/syscall.h>`, `SYS_*` | every program built with our musl |
| **Syllable's own calls** | 4096 and up | `kernel/syllable_calls.c`, table `g_apSyllableCalls` | our musl fork: `src/syllable/`, numbers `SYS_syllable_*` in `src/syllable/syscall_syllable.h`, functions in `<syllable/...>` | programs built with our musl that need what Linux lacks |
| **The old native interface** | Syllable 0.6.7's numbers (`include/atheos/syscall.h`) | `kernel/syscall.s`, its table, and the `sys_*` functions it names | the released glibc port | the programs of the released image only, which no test starts since 2026-12-15 and only the super user can start; it is to be removed |

A program built with our musl has the first two kinds. The kernel decides
this when it starts the program: a program that `load_linux_program()`
can map gets `pr_bLinuxCalls`, in `sys_execve()`, and from then on a call number is looked up as follows
(`get_linux_call()`): the bits from 12 up choose the table, 0 for Linux's
and 1 for Syllable's, and the 12 bits below give the place in it. A
program of the released system has only the old interface, whose numbers
mean other things.

## Linux's calls

Linux's numbers, with Linux's arguments and Linux's meaning, so that musl
runs unchanged and ported programs need no changes for the kernel. A call
that Syllable can do differently still behaves as Linux's does here, and
the kernel translates. Nothing that is not a Linux call goes in this table.

## Syllable's own calls

These are what Syllable has and Linux does not: file systems
(`initialize_fs`), attribute types and indexes, message ports and areas.
Each keeps the name, the arguments and the meaning it had in Syllable, and
most of them are the same kernel function that the old interface calls.
There is no wrapper library: the musl fork has each one as a bare system
call, one file each, built into `libc` like the rest of musl.

- **Kernel:** a call is added to `g_apSyllableCalls` in
  `kernel/syllable_calls.c`, at the next free place. Its number is that
  place plus 4096 and is never changed or reused.
- **Header:** the types and constants of a call, and the declaration of
  its function, go in one header per topic in the kernel's headers for
  programs, `kernel/headers/syllable/` (owner, 2026-12-12). The kernel uses
  the same types from there, so each is defined once; the declarations of
  the functions are inside `#ifndef __KERNEL__`, as they are the C
  library's, not the kernel's. musl has no copy: `tools/build-musl.sh`
  builds it with the kernel's headers.
- **musl:** the number goes into `src/syllable/syscall_syllable.h` as
  `SYS_syllable_NAME`, and the function in `src/syllable/NAME.c`. The
  `syllable_` prefix keeps the numbers apart from Linux's `SYS_*`. Because
  the header is not `<sys/syscall.h>`, a program cannot use one by number
  by mistake.
- **A program** includes `<syllable/msgport.h>`, `<syllable/areas.h>` or
  `<syllable/filesystem.h>`. Those includes show that it uses Syllable's
  calls. The calls return -1 and set `errno` on failure, as every musl
  function does.

The headers have:

| Header | Calls |
|---|---|
| `<syllable/filesystem.h>` | `initialize_fs`, `stat_attr`, `write_attr`, `create_index`, `remove_index`, `stat_index`, `list_indexes`, `query`, `get_directory_path`, `get_mount_point_count`, `get_mount_point`, `get_fs_info`, `watch_node`, `delete_node_monitor` |
| `<syllable/msgport.h>` | `create_port`, `delete_port`, `send_msg`, `get_msg`, `send_msg_x`, `get_msg_x`, `raw_send_msg_x`, `raw_get_msg_x`, `get_msg_size`, `get_port_info`, `get_next_port_info`, `make_port_public`, `make_port_private`, `find_port`, `set_app_server_port`, `get_app_server_port` |
| `<syllable/areas.h>` | `create_area`, `clone_area`, `delete_area`, `remap_area`, `get_area_info` |
| `<syllable/sysinfo.h>` | `get_system_info` |
| `<syllable/threads.h>` | `get_thread_info` |
| `<syllable/pci.h>` | `get_pci_info` |

`remap_area()` maps any physical memory into an area, the kernel's
included, so it is for the super user only, as Linux's `/dev/mem` is.

`<syllable/messages.h>` has the codes of the messages, `M_NODE_MONITOR`
for one, which libsyllable uses too. `<syllable/types.h>` has the types they share (`port_id`, `area_id`,
`status_t`, `bigtime_t` and the others), with their old names.
`open-items.md` (item 82) lists what the old interface has that is not yet
here.

Where Linux has a call for what an old Syllable call did, the new
interface has Linux's instead, and libsyllable is ported to it: the name
of a thread is `prctl(PR_SET_NAME)` (`pthread_setname_np()`), its priority
`setpriority()`, and turning the machine off `reboot()`.

## The old native interface

These are Syllable 0.6.7's calls, at its own numbers, for the binaries of
the released image. No test starts one since 2026-12-15, so nothing checks
these calls any more. Nothing new goes into them, and they are to be removed. Several of its calls have
the names of Syllable's own calls (`create_port`, `send_msg`) or of Linux's
(`open`, `read`) at other numbers. The glibc 2.7 port in
`system/apps/utils/Builder/packages/Syllable/glibc-2.7` shows how it was
used.
