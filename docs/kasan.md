# KASAN and the other memory checks of the Debug kernel

A Debug build (`CMAKE_BUILD_TYPE=Debug`, `~/build-debug`) checks how the
kernel and its drivers use memory, so that a bug is named at the access that
makes it, with its call stack, instead of being found hours later from what
it broke. The owner asked for the best checking that can be done, in Debug
builds only, whatever it costs in speed and memory (2026-12-13). Release
builds have none of it. What is left is open item 112.

The last bugs before it show why: the tmpfs node freed twice, the ISO 9660
read past a block, and open item 109, a one-byte write past a buffer on the
stack, each took hours to find. These checks would have named each one at
the faulting access. Turning them on found seven more bugs in the kernel
and its drivers, and reading the code for them five; all are fixed, in the
commits between the KASAN steps.

## What is checked

- **KASAN**, generic, as Linux has it: GCC's `-fsanitize=kernel-address`
  in the kernel and every driver, the boot modules too. Every load and store
  of C code is checked against shadow memory: reads and writes past
  `kmalloc()` blocks, global variables, stack variables and `alloca()`
  blocks; use after `kfree()`; use of a stack variable out of its scope; use
  of a free page; a second `kfree()` of a block, or a `kfree()` of memory
  that `kmalloc()` did not give. The string functions check what they touch,
  and so do the atomic and bit operations, which are assembly. The two pools
  that keep freed objects themselves, the inodes and the block cache's
  blocks, poison them.
- **The stack protector** in every function (`-fstack-protector-all`, with
  one global guard word, `-mstack-protector-guard=global`): a write past a
  stack variable that KASAN does not see, from code it does not check or
  one that jumps over the redzones, stops the kernel as the function
  returns, and the function is named.
- **A guard page under each thread's kernel stack**, and the double fault
  handled in a task of its own: a thread that runs off its stack is
  reported, with its call stack, instead of overwriting what lies under the
  stack or resetting the machine. A frame larger than a page touches each
  page as it is made (`-fstack-clash-protection`), so no frame jumps over
  the guard. A use of a guard page through a pointer is reported by KASAN
  and then by the page fault, which kills the thread.
- **A free page on each side of a kernel area**, so that a use past either
  end of one faults instead of reaching the next.
- **UBSan** in trap mode, as before ([milestone-1.md](milestone-1.md)).
- **Timing and context checks** (`kernel/debugcheck.c`, 2026-12-14,
  owner): a watchdog for processors that run with interrupts off and for
  threads that wait long for a lock, sleep checks, the spinlocks'
  assertions, and delays that make races show; see below.

## Reading a report

    KASAN: use after kfree() at 02771440, a read of 1 bytes at 02771440
    By thread 1 (init(-1)) on processor 0, from:
    0 -> 00100db6
    1 -> 00101f16
    ...
    It is 8 bytes into a freed 40-byte block at 02771438, allocated by thread 1 at:
    0 -> 00100d3f
    ...
    and freed by thread 1 at:
    0 -> 00100d50
    ...
    The shadow, one byte for each 8 bytes:
      02771400: fc  fc  fc  fc  fc  fc  fc  fb [fb] fb  fb  fb  fc  fc  fc  fc
    KASAN: end of report

`tools/decode-fault.sh -b ~/build-debug LOG` gives each address its
function and line, in the kernel and, for an address printed as
`driver+offset`, in that driver. A report about a global variable names it
and its file; one about a stack variable, its frame. The kernel goes on
after a KASAN report. Each place, the access and its caller, is reported
once, 256 places at most.

The other reports stop the CPU, since what faulted cannot go on:
`Stack protector: a stack frame was overwritten in the function at:` and
`Kernel stack overflow: the thread ran off its stack (...) into the guard
page under it`, followed by `Double fault: eip ..., esp ..., ebp ..., last
page fault at ...`, each with its call stack and then `kernel panic`. A use
of the page between kernel areas is an `Invalid pagefault` of the kernel,
which kills the thread; so is a use of a guard page through a pointer,
after KASAN's report, and both say that it is in the guard page under this
thread's stack, or under the stack that starts at an address.

Every test that reads the kernel's log fails on `KASAN: end of report` and
on a panic.

## Its own tests

Debug builds have eight more tests, each a boot with a kernel parameter that
makes bugs on purpose (`kernel/kasan_test.c`):

- `kasan_test` (`kasan_test=true`, and the driver `kasan_driver_test` as a
  boot module): one bug of each kind KASAN reports, in the kernel and in a
  driver; each must be reported, in the function that has it.
- `stack_protector_test`, `stack_overflow_test`, `area_gap_test` and
  `guard_page_test` (`tests/panic_test.cmake`): a write past an array in a
  function KASAN does not check, a thread that recurses until its stack runs
  out, a read past a kernel area, and a read through a pointer into the
  guard page under the thread's stack.
- `kasan_smp_test`, `stack_overflow_smp_test` and `guard_page_smp_test`:
  three of them on two processors, where the kernel makes its bugs on the
  second (`run_self_tests()` in `init.c`); the reports must come from there.

## How it is built

**Shadow.** One byte for each 8 bytes of kernel memory, at
`(address >> 3) + 0x70000000`: the top 256 MB of kernel space, which kernel
areas end below. The shadow of the memory that the kernel maps one to one,
from 0 to the memory size, is real pages from the start, 1/8 of the memory.
The rest of kernel space, where kernel areas and drivers go, has one page of
zeros mapped read-only as its shadow (all valid) until something writes
there: the page fault then gives that page of the shadow a page of its own,
and the shadow of a kernel area that goes away is cleared. Addresses from
2 GB up are user memory, which the checks pass without looking. A
`memsize=` past 1.5 GB is cut to it in such a build.

**Early boot.** GCC writes the shadow of stack variables at the start of
each function, before the kernel has page tables. `kasan_early_init()`, the
first thing the kernel does, turns paging on with 4 MB pages that map every
address to itself, except the shadow of the boot stack, a page that the
kernel's own page tables keep. No function of the boot path had to be left
unchecked for it.

**The checks.** Out of line: every access calls one of the `__asan_*`
functions in `kernel/kasan.c`
(`--param asan-instrumentation-with-call-threshold=0`), which passes
everything until the shadow is ready. `kasan.c`, `kmalloc.c` and `mman.c`,
which write the shadow, are built without the checks; so are the first
function of a starting processor, which runs before paging, and
`trace_stack()`, which reads frames whatever they hold. Frames are aligned
to 8 bytes, which the shadow can describe: GCC realigns them, told that a
function may be entered at any multiple of 4 (`-mincoming-stack-boundary=2`),
as the assembly entry code does. `alloca()` and VLAs are checked
(`asan-instrument-allocas`, which GCC leaves off for the kernel), and stack
variables out of their scope (`-fsanitize-address-use-after-scope`).

**The heap.** Each `kmalloc()` block has KASAN's record after its header,
which says who allocated and freed it (call stacks, each kept once), and a
redzone after it, sized as in Linux; both are poisoned. `kfree()` fills the
block with `0x6b`, poisons it, and puts it in a quarantine of a 32nd of the
memory before `kmalloc()` may give it again. Pages on the free list are
poisoned. On the way, `kmalloc()`'s cache of free pages, kept by page order
and taken by bucket index, lost memory under pressure; that is fixed for
both builds.

**Stacks.** Redzones make frames larger: a kernel stack is 15 pages (5 in
Release), a starting processor's 16 KB and the boot stack 32 KB. Frames
left without their epilogues are forgotten in the shadow: below the
registers of a thread the scheduler switches away from, above them for a
kernel thread that becomes a program, in the v86 code's
`return_to_32bit()`, and before a function that does not return.

**Globals.** GCC gives every global variable of a checked file a redzone
after it and a constructor that registers them. `kasan.lnk`, linked before
`kernel.lnk`, places the kernel's `.init_array`, and `kasan_init_late()`
runs it; the driver loader runs a driver's (`DT_INIT_ARRAY`) after
relocating it.

**Drivers.** Built with the same options; `ksyms.c` gives them the
`__asan_*` functions, the string functions and `memcpy()`, which GCC calls
for a struct copy after checking it. The loader keeps a table of the
drivers' address ranges, so that a report names a driver and the address
in it from any context, with interrupts off too.

**String functions.** In a checked file, `<kernel/string.h>` makes `memcpy()`,
`memmove()` and `memset()` GCC's built-ins, which become `__asan_memcpy()`
and the others (`asan-kernel-mem-intrinsic-prefix`): they check both ranges
and then copy. The other string functions are the C ones of
`lib/string.c`, which are checked like any code; they now do what the
assembly ones of Release builds do.

**Atomic and bit operations.** `<atheos/atomic.h>` and `<kernel/bitops.h>`
are inline assembly, whose memory GCC does not see. In checked code, each
operation calls the check for its word first, as Linux does, so that a
reference count or a spinlock in a freed object is reported.

**Pools.** The inodes on `vfs/inode.c`'s free list and the free blocks of
`bcalloc.c` are poisoned while free, except the links that the pool itself
keeps in them (`kasan_poison_pool_object()`). Nothing else in the kernel or
the drivers keeps freed objects of its own: the packet buffers and the USB
controllers' descriptors go back to `kfree()`.

**The stack protector.** The guard is one word, `__stack_chk_guard`, with
no zero byte, so that a string written past its array always changes it.
`__stack_chk_fail()` prints the function and its callers and calls
`panic()`.

**Guard pages.** A kernel stack is a `kmalloc()` block two pages larger
than the stack, so that a whole page under the stack can be taken out of
the page tables that all memory contexts share for the kernel; it goes back
in when the thread ends, and the block goes through the quarantine like any
other. Its page table entry is 0, not just marked not present: the page
fault handler takes a not-present entry that still holds a page for one
that another thread is loading, and would try again for ever. Its shadow
has a value of its own, so that KASAN names it. The stack of a thread that ran off its end cannot take the page
fault, which makes a double fault, so the double fault is a task gate: its
TSS, at the GDT entry after the TSS of each CPU, has a stack of its own.
Each CPU has its own GDT and such a TSS, so that two CPUs can report at
once. The handler reads the registers of what faulted from the CPU's TSS,
reports them with the thread's stack and call stack, and stops that CPU.

**Kernel areas.** `find_unmapped_area()` looks for room for a kernel area
and a page on each side of it, and puts the area between the two pages.
On the way:
deleting a remapped area left its page table entries, so its addresses
still reached the physical memory it had mapped; that is fixed for both
builds.

## Timing and context checks

As Linux's lockup detectors, hung task detector, `might_sleep()` and
`CONFIG_DEBUG_SPINLOCK`, with a delay injection of our own
(`kernel/debugcheck.c`, `SYLLABLE_DEBUG_CHECKS` and `DEBUG_SPINLOCKS`,
Debug only). The boot log says which are on, with a line that begins
`Debug checks:`.

- **The watchdog.** Each processor counts its timer interrupts and watches
  the next one's count. A processor whose count has not moved for
  `debug_lockup=` seconds (10) has run that long with interrupts off: it is
  reported (`Watchdog: processor N took no timer interrupt`), and an NMI
  makes it print its registers and its call stack. A thread `watchdog`
  looks every 3 s for threads that have waited `debug_hung_wait=` seconds
  (60) for a lock another thread holds, and names the waiter, the lock and
  the holder, with what the holder waits for in turn.
- **Sleep checks.** A wait on a semaphore, or a sleep, with interrupts off
  or in an interrupt handler is reported once for each place it is called
  from (`Sleep check:`), with its call stack, whether or not it had to wait.
  Such a wait may switch threads while a spinlock is held, or wait for ever
  for an interrupt that cannot come. They are off once the system shuts
  down, as Linux's are, since ACPI powers off with interrupts off, and
  while a fault report names the frames of a call stack (`print_symbol()`,
  which takes the area table's and the images' locks), as Linux has none
  in its oops (owner).
- **Spinlocks.** A spinlock must be taken with interrupts off: its holder
  may otherwise be preempted, and as spinlocks nest per processor, another
  thread on the same processor then takes it too. The assertions of
  `include/kernel/spinlock.h` say so, and that a lock is let go of by the
  processor that holds it (`Assertion failure`).
- **Delays.** At one place in `debug_delays=` (256) of those where another
  processor's code may run next (a lock let go of, a thread woken, an
  interrupt that comes in), the processor waits 1 to 50 microseconds, so
  that races show in ordinary runs. `debug_delays=0` turns them off.

Each kind of report fails the test that has it. `debug_checks_test` makes
each happen once on purpose and checks that it is reported. The checks make
the Debug tests about 15% slower (`processes_test` alone: 52 s without
them, 60 s with them, measured 2026-12-14); the Debug tree's tests that boot
a system wait twice as long as Release's (`SYLLABLE_TEST_TIME_SCALE`, read
by `run_qemu.sh` and `image_talk.sh`), as with four processors some ran out
of time.

On the way: about twenty drivers took spinlocks with interrupts on,
`linux_compat.h`'s `spin_lock()` and `spin_lock_irq()` among them, and the
USB bus, the USB hub driver, ACPI's embedded controller and the serial and
console drivers waited, or unlocked twice, under a spinlock. The fixes are
in both builds.

A test that stops going on, in Debug, also gets the kernel call stack of
every thread that is not running: `run_qemu.sh` types the kernel
debugger's `trace_threads` after `ps` and `ls_sem`. The stacks are followed
from the registers `Schedule()` saved, by frame pointers, which only the
Debug kernel keeps, so the command is in the Debug kernel only. Addresses
in the kernel are named with `addr2line -f -e kernel/kernel.so`; a
driver's are printed as `driver+offset`, as in KASAN's reports.

## Cost

Debug builds only, and not a concern there (owner). Memory: the shadow,
1/8 of the memory; the quarantine, up to 1/32; the redzones; and a kernel
stack of 128 KB of `kmalloc()` where Release has 20 KB. Time: all checks are
calls at `-O0`. All Debug tests at once, 8 at a time, take about 4 minutes
where Release takes 1.5 (measured 2026-12-13 on the build host). The tests
that do the most work take 3 to 6 times as long: `install_test` 172 s
against 30, `network_test` 114 s against 37, `boot_disk_test` 181 s against
75. None has reached its time limit.

## In CI

CI builds the Debug tree and runs its tests on every push, in a third job
beside the two Release ones (`.github/workflows/kernel.yml`, owner,
2026-12-13), since no other build runs these checks. A report fails the
test that has it, as on the build host; the logs are kept as `logs-debug`.
