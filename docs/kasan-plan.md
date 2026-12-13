# KASAN and the other memory checks for the kernel

The next task (owner, 2026-12-13): the best memory checking the kernel and
its drivers can have, no effort spared, because everything built on top of
them is only as good as they are. Open item 112. This plan is for the Debug
build, where speed and memory matter least; what may also go into Release is
said for each part.

What the last bugs show: the tmpfs node freed twice, the ISO 9660 read past
a block, and open item 109, a one-byte write past a buffer on the stack,
each took hours to find from their effects and would have been named at the
faulting access by these checks.

## The parts

1. **KASAN**, generic, as Linux's: GCC's `-fsanitize=kernel-address`, one
   shadow byte for each 8 bytes, for the kernel and every driver, the boot
   modules too. It catches reads and writes past heap objects, globals and
   stack variables, use after free, use after scope, and double or invalid
   frees, and reports where the memory was allocated and freed.
2. **Stack protector** (`-fstack-protector-strong`, with
   `-mstack-protector-guard=global`, since the kernel has no thread-local
   storage at `%gs`): a canary next to the
   return address of each function with arrays or address-taken locals,
   checked before it returns. It names the function whose frame was hit, as
   in item 109, also where KASAN's redzones are not, such as a write through
   a stale pointer into a live frame.
3. **Guard pages under kernel stacks**, with a double-fault task: an overflow
   faults at once and is reported, instead of overwriting the memory below a
   stack, which is now a 20 KB `kmalloc()` block with one word checked when
   the thread is deleted. Kernel stacks move to kernel areas, each with an
   unmapped page below it; that costs addresses, not memory. A fault on a
   full stack cannot push its frame there, so the double fault becomes a task
   gate with a stack of its own, which reports the thread and its stack.
4. UBSan in trap mode is there already (Debug).

## KASAN: the design

**Shadow.** `shadow(a) = (a >> 3) + 0x70000000`, for the kernel's range
0-2 GB, which needs 256 MB of addresses: the shadow is at
`0x70000000-0x7fffffff`, the top of kernel space, and kernel areas are kept
below it (`find_unmapped_area()`, which now ends at a hard-coded
`0x7fffffff`, gets a named limit; the memory size, capped at 1.5 GB, also
when given as `memsize=`, stays below it). The kernel's page directory
entries for 0-2 GB are shared by every memory context, so the shadow is
mapped once, before the first context is copied.

- The shadow of physical memory, which the kernel maps one to one from 0 to
  the memory size, is backed by real pages at boot: 1/8 of memory, 64 MB
  with QEMU's 512 MB.
- The shadow of the rest of kernel space, where kernel areas and drivers
  go, is one shared read-only page of zeros (all valid), until an area is
  created there: then its part of the shadow gets real pages, given back
  when the area is deleted.
- Addresses from 2 GB up are user memory, which the kernel also reads
  directly in places (`get_user()`, `strncpy_from_user()`); the checks pass
  them without looking.

**Checks out of line.** All loads and stores are checked through calls
(`--param asan-instrumentation-with-call-threshold=0`), so that one C
function sees every access: it passes everything until the shadow is ready
and user addresses, and reports. Slower than inline checks, but the Debug
build is `-O0` anyway. GCC writes the redzones of stack variables inline,
straight into the shadow, at each function's entry and exit.

**Early boot.** The kernel runs with paging off until `enable_mmu()` in
`init_kernel()`; the shadow is mapped right after it. What runs before is
built without instrumentation (an attribute on each function: the boot path
of `init.c`, `init_cpuid()`, `init_random()`, `init_descriptors()`,
`init_irq_controller()`, `init_pages()`, `init_kernel_mem_context()`, and
`printk()` with what it calls); with paging off, a redzone written by one of
them would go to physical memory at 1.75 GB. The shadow's page tables are
built with paging still off, so the shadow is there the moment paging is on.
A build check walks the call graph from the boot path (GCC's
`-fcallgraph-info`) and fails if a function on it is instrumented, so none
is forgotten.

**The heap.** `kmalloc()` in a KASAN build:

- block sizes in multiples of 8 (some buckets now give 4-byte aligned
  blocks, which the shadow cannot describe);
- a redzone after every object, at least 16 bytes, where the allocation's
  call stack is kept; the 8-byte header before it is the left redzone;
- `kfree()` reports a double or invalid free, marks the object freed, keeps
  its call stack, and puts it in a quarantine, about 1/32 of memory, so that
  freed memory is not handed out again soon; the oldest leaves the
  quarantine for the free list.

The page allocator marks pages valid when it hands them out and freed when
they come back. Pools that keep freed objects themselves, as the inodes in
`vfs/inode.c` and the block cache's blocks in `bcalloc.c`, mark them at
their own allocation and free, which is how the tmpfs double free would
have been caught; the rest are found by reading the code for free lists.
Found in the research: `kmalloc()`'s cache of free pages is filled by page
order and taken by bucket index, so under memory pressure an area of 2 or 4
pages is used as one and the rest leaks; fixed with this work.

**Stacks.** Redzones make frames larger: kernel stacks get 40 KB in a KASAN
build, the boot stack (8 KB in `intel.s`) and the processors' start stacks
more too. Functions that switch stacks or never return are left
uninstrumented (`DoSchedule()`, `Fork()`, `do_call_v86()`,
`return_to_32bit()`); `__asan_handle_no_return()` clears the current
stack's shadow below the stack pointer.

**Globals.** GCC registers the redzones of global variables from
constructors in `.init_array`, which nothing runs now: the kernel runs its
own after the shadow is ready, and the driver loader runs a driver's after
relocating it, and its `.fini_array` before unloading it.

**Drivers.** They are built the same way and call the checks through the
kernel's symbol table: `ksyms.c` gets the `__asan_*` functions.

**Not instrumented.** The allocators' own code (`kmalloc.c`, `mman.c`, the
inside of `bcalloc.c`), the KASAN code, the assembly entry code, vm86 and
BIOS calls (`virt86.c`), the processors' start code, `trace_stack()` and the
other code that reads arbitrary memory on purpose (the debugger).

**Reports.** `KASAN: <what> <read|write> of <size> bytes at <address>`,
with the call stack, the shadow around the address, and for heap memory the
object, its size, and where it was allocated and freed; the kernel goes on,
reporting an address once. `tools/decode-fault.sh` decodes them, and every
test that reads the kernel log fails on one.

**Its own test.** A driver with one deliberate bug of each kind, run at boot
when a kernel parameter asks, in a Debug test that checks each report.

**Cost** (Debug only): memory, 1/8 for the shadow, 1/32 for the quarantine,
and the redzones; time, perhaps two or three times slower, to be measured;
some tests' time limits may have to grow.

## Steps

Each step builds, boots and passes the suites before the next, in small
commits; what the checks find is fixed as it is found.

1. The shadow and the KASAN core, nothing instrumented yet.
2. The kernel instrumented, with the early-boot exceptions and their test.
3. `kmalloc()`: sizes, redzones, call stacks, quarantine, double frees; the
   page allocator; the page-cache fix.
4. Globals: `.init_array` in the kernel and the drivers.
5. The drivers instrumented.
6. The pools.
7. The KASAN test, and every test failing on a report.
8. The stack protector.
9. Guard pages and the double-fault task.
10. CI runs the Debug suite, if the owner decides so.

## To decide

- **KASAN in every Debug build, or a build of its own.** Recommended: every
  Debug build. Debug is already the checking build (UBSan, `-O0`), and a
  third build tree is one more thing to keep built and tested.
- **The stack protector in Debug only, or in Release too.** Recommended:
  Release too, as Linux and the distributions ship it, since a smashed
  stack in the field is then named instead of returning into nowhere; the
  size and time are measured first and reported, as the policy asks.
- **Guard pages in Debug only, or in Release too.** Recommended: Release
  too; they cost addresses only, and a kernel stack overflow is as likely
  outside the tests.
- **A Debug job in CI.** Recommended: yes, the Debug suite with KASAN on
  every push, beside the two jobs there now. It costs CI time, perhaps
  twice the build-and-boot job.
