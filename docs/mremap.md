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

## M1 manual measurement

Performance tests are excluded from the default build and CTest.
Run the same benchmark source on each kernel, once per CPU profile.

```sh
sh tools/benchmark-remap.sh ~/build-i686 qemu
sh tools/benchmark-remap.sh ~/build-i686 vhd
```

The second command creates a fixed remap.vhd. Boot a disposable copy
on Hyper-V and run `/boot/remapbench`. Use two CPUs and 512 MiB on
both hypervisors. The baseline uses the kernel from 812bf31cd, which
returns ENOSYS. For direct calls the program then maps a new region,
copies the retained prefix and unmaps the old one. The allocator case
uses real musl on both kernels. All source pages are touched before
timing and checked afterwards. The caller does not touch the new tail
during timing. A guard page forces relocation in the move case.

Milliseconds per resize, before → after. Each number is the median
of three batch averages of five operations. A fast resize can complete
within one guest tick. On the tested guests, divide each batch's TSC
delta by the full run's ticks per microsecond and by 5,000. The
clock calibration spans setup and verification too. The reported
resize costs exclude both. The results are estimates on virtual CPUs.

| Guest | Build | Grow 16→24 MiB | Move 16→24 MiB | Shrink 16→8 MiB | musl realloc 16→24 MiB |
| --- | --- | ---: | ---: | ---: | ---: |
| Hyper-V | i686 | 105.80 → 0.030 | 104.06 → 0.233 | 51.72 → 0.276 | 107.56 → 0.055 |
| Hyper-V | sse2 | 102.80 → 0.028 | 104.30 → 0.223 | 51.97 → 0.272 | 106.19 → 0.056 |
| QEMU TCG | i686 | 705.52 → 0.155 | 389.29 → 1.289 | 337.94 → 0.973 | 387.75 → 0.254 |
| QEMU TCG | sse2 | 716.86 → 0.137 | 379.96 → 0.867 | 352.68 → 1.094 | 406.88 → 0.264 |

Each new allocator run kept the original address in all 15 trials.
Forced moves always changed address. The large gains include avoiding
first-write page faults on the copy. They do not predict a video frame
rate change. Release kernel size went from 688,500 to 689,844 bytes
(+0.20%). Installed root and ISO sizes were unchanged.

Both Release profiles passed the QEMU and Hyper-V checks including
pressure with 96 MiB and swap enabled on disposable disks. The Debug
QEMU kernel used KASAN and lock-order checks. Both CPU profiles also
ran the [Stage 3G format suite](playback-formats.md). The benchmarks
cover synthetic allocations. Physical hardware and forced page-table
allocation failure remain to be tested.
