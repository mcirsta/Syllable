# Private memory resizing (M1–M4)

The i386 Linux call 163 now serves musl's existing `realloc` path for
large allocations. Neither libc nor applications need changes. The
allocator attempts `mremap` when both allocations are large enough for
individual mappings and the page count changes. If that fails, it can
still allocate, copy and free.

## Scope and implementation

[The syscall](../system/sys/kernel/kernel/linux_calls.c) accepts an
aligned source and positive lengths, rounded up to pages. Flags are
zero or `MREMAP_MAYMOVE`. Only a whole, private, anonymous mmap area
in the current process is eligible. A flag in the area records its
origin across fork and splits. A matching name is insufficient. Shared,
borrowed, granted, file, device, locked and native areas are excluded.
See [open item 4](open-items.md) for the limits.

[The area manager](../system/sys/kernel/kernel/areas.c) waits out fork
and pending swap transfers. It keeps the area table locked through
validation and commit.

- **M2** grows into an adjacent gap with zero pages or releases a tail.
  Without permission to move, blocked growth returns ENOMEM. The page
  table allocator reserves all tables before publishing entries and
  unwinds partial allocations on failure.
- **M3** reserves a free destination before changing the source. It
  revokes user access and flushes CPU translations before moving or
  freeing pages. If this flush times out, the source protections are
  restored. A move transfers the existing entries, including copy-on-write
  restrictions and swap slots. Only the extension starts zeroed.
- **M4** exercises rejection, preserved data on failure, protection
  faults, fork isolation, cross-thread address reuse and real musl
  resizes in `remap_test`. The [swap tests](swap-performance.md) move
  a live working set under pressure. The diagnostic build with
  `SYLLABLE_SWAP_TEST=ON` also forces two pages out, checks that a move
  preserves both slots and that shrinking releases just one. Disk swap
  remains off by default.
