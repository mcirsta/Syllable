# Optional disk swap and performance

The [stage 4 measurements](#stage-4) compare the current pager with
`0aeb67571`. The first measurements below are the original stages 1 to 3
baseline. Use `enable_swap=true` to opt in. Compressed memory is deferred.

## What stages 1 to 3 do

Swap stays off unless the kernel command line contains `enable_swap=true`.
Use a writable AFS boot volume with 1 KiB blocks and more than 64 MiB free.
The kernel exclusively creates `/boot/syllable.swp`, unlinks it while open
and holds the file until shutdown. An existing file or failed setup leaves
swap off. The fixed 64 MiB file has 16,383 usable 4 KiB slots. Data on disk
is unencrypted. Unlinking the file does not erase the underlying blocks.

1. A slot identifies data only. The fault handler checks the current area
   permissions, including changes while absent. After a private fork each
   reader gets a private frame. The slot lasts until its last reference
   goes away. A shared clone first brings back any private pages on disk
   and repeats the access checks. It can fail with `ENOMEM` under pressure.
2. The kernel replaces the mapping and waits for other CPUs to invalidate
   it before writing. It pins the frame and drops the area table lock for
   disk I/O. Other faults on absent pages of that area wait. A failed
   write restores the mapping. A failed read keeps the slot and discards
   the incomplete frame. A user fault that cannot read the page can
   deliver `SIGSEGV`.
3. Only private, unlocked anonymous user pages with one physical reference
   qualify, including heap and user stack pages. Skip shared mappings,
   outstanding grants, kernel, file-backed, remapped, write-combined and
   locked areas. Drivers must keep DMA buffers locked for the whole time
   the device uses them.

The initial policy tried one eviction on a user fault below 512 free pages
(2 MiB). It scanned from a saved position and gave accessed pages a second
chance. AFS zero-filled the file on setup. The kernel flushed the runs and
asked the cache to release growth above 4 MiB before allowing page I/O.
In an early 64 MiB run a 2,000-page trigger caused about 13,000 page-ins
with only 94 slots occupied. Check for this kind of churn when tuning.

## Default-off comparison

Baseline `45abc62bc` and the stages 1 to 3 Release build. QEMU i386 with
two virtual CPUs, 512 MiB, direct kernel boot and the same guest binary.
Each column gives the median guest time in milliseconds across three
fresh boots of seven measured rounds each. Round zero warms up each boot.
The largest observed increase was 3.82%. Host scheduling and emulation
affect these timings. They do not predict native disk latency.

| Batch | Before | After | Change |
| --- | ---: | ---: | ---: |
| Map 8 MiB and write each of 2,048 pages | 188.252 | 185.701 | −1.36% |
| Increment a byte on each resident page 1,000 times | 262.492 | 272.509 | +3.82% |
| 20 read-only and writable transitions, write every fourth page | 58.121 | 52.475 | −9.71% |
| Fork, child writes every page, wait and verify isolation | 192.555 | 197.982 | +2.82% |

GNU `size` on `kernel.so` went from 1,097,837 to 1,064,721 bytes
(text +676, data unchanged, BSS −33,792). Dropping the age field saves
another four bytes per physical page, 512 KiB at 512 MiB of RAM.
Enabling swap allocates a 64 KiB reference table plus the file extent
list and a wait semaphore. It adds no daemon or library.

To repeat from the repository root in Arch WSL, set `build` to each
Release tree in turn. Use the same binary for both builds.

```sh
build=$HOME/build-kernel
work=$(mktemp -d)
~/tc/gcc-i386/bin/i386-linux-musl-gcc -pie -fPIE -O3 -Wall \
    system/sys/kernel/kernel/tests/vmbench.c -o "$work/vmbench"
echo /test/vmbench > "$work/bench.sh"
for n in 1 2 3
do
    SYLLABLE_TEST_CPUS=2 sh tools/guest-run.sh -b "$build" -t 90 \
        "$work/bench.sh" "$work/vmbench" > "$work/$n.log"
done
grep -h '^vm [1-7] ' "$work"/*.log
```

## Verification with swap enabled

For a separate comparison, alternate three fresh Limine disk boots per
setting on the new Release kernel, with the same CPUs, RAM, guest program
and warm-up as above. Put `vmbench` on a disposable disk with `afscp`,
boot with `bootmode=text` and run `/boot/vmbench`. Add `enable_swap=true`
on the enabled boots. All three enabled runs reported zero transfers.
This measures the cost after setup when the workload fits in RAM. The
timings exclude boot and file allocation.

| Batch, median ms | Off | On | Change |
| --- | ---: | ---: | ---: |
| Map and first writes | 189.060 | 190.130 | +0.57% |
| Resident writes | 276.940 | 272.915 | −1.45% |
| Protection changes and writes | 55.995 | 56.862 | +1.55% |
| Fork and private writes | 200.739 | 199.313 | −0.71% |

Guest clock samples varied, including one 15.346 ms resident batch on
the second disabled disk boot. Keep all measured rounds in the median.

`swap_test` boots a separate copy of the AFS disk with 96 MiB of RAM.
It fills private pages and checks every word in reverse order. Shutdown
must report both page-outs and page-ins. A two-CPU Release run recorded
650 out and 293 in. The Debug run with KASAN recorded 505 out and 279 in.
Counts vary with free memory and the other processes. Some pages are
unmapped without another read. A separate 64 MiB run wrote beyond the
initial free-page count and checked both ends of each page.

For deterministic failures configure a **test build** with
`-DSYLLABLE_SWAP_TEST=ON`, build it, then run
`ctest --test-dir "$build" -R '^swap(_fault)?_test$'`.
Only this build has call 4135. It forces eviction in the caller, reports
slot use and simulates I/O errors. The test covers failure rollback,
protection changes while absent, a private fork, concurrent readers,
32 evictions racing a writer, unmap, cloning and excluded mappings.
Keep this switch off on shipped kernels.

Debug fault tests passed with two and four CPUs. Both recorded 36 page-outs
and 36 page-ins. The writer kept all 2,097,152 increments. An existing
`/boot/syllable.swp` containing a sentinel survived an attempted startup
and swap stayed off. Offline `fsck.afs` reported no errors on the checked
disks after shutdown. The failure test makes a completed disk transfer
return an error to the pager. Real controller faults remain untested.

## Stage 4

AFS reserves extents on a new, empty, unlinked file through a kernel-only
request. Its readable length stays zero. This avoids writing 64 MiB of
zeroes or caching those writes on every enabled boot. Ordinary writes and
truncation still zero-fill gaps. The pager drains outstanding writes to
the reserved blocks and reads only slots it has written. A binary search
finds the first physical run of a transfer, even on a fragmented disk.

With swap enabled, a sleeping pager wakes on low free memory. The low
watermark is one page per 96 pages of RAM, clamped to 192–512 pages.
The normal target is 125% of that watermark. The pager first tries cold,
clean cache blocks, preserving roughly 1–2 MiB of cache depending on RAM.
It skips dirty, busy or callback-bearing blocks. If the cache lock is
busy, it can proceed to private memory. Other cache users and the existing
flusher can change the cache size independently.

The pager remembers a handle and address. Each search under the area lock
has a budget of 256 area or page checks, then releases the lock. Adjacent
eligible pages in one area can share a TLB flush and a write of up to
eight pages. One 32 KiB staging buffer handles scattered physical frames.
After a short transfer the kernel restores the whole batch. No per-page
list or new library is needed. Swap-off boots allocate no pager thread,
staging buffer, swap file or slot table.

Foreground reads can draw on the reserve down to half the low watermark.
At that point a fault can attempt one bounded search and single-page
write. The worker handles longer searches. Concurrent pressure requests
share a wakeup. A foreground read can shorten a pending refill to the
emergency watermark. The kernel joins the pager before closing the file.

### Measuring pressure

Build the Release image first. The manual benchmark uses a fresh disk
per run, leaves the guest and kernel logs in the printed directory and
checks the unmounted AFS volume. The arguments select the build, RAM
in MiB, virtual CPU count and run count.

```sh
sh tools/benchmark-swap.sh ~/build-kernel 96 2 3
SWAP_DRAW=1 sh tools/benchmark-swap.sh ~/build-kernel 96 2 1
```

The guest writes and checks the first and last words of each 4 KiB
page, reading in reverse order. The mapping is guest physical memory
minus 12 MiB, independent of free memory at launch. This keeps the work
fixed across kernels. The last 3,072 writes and reads are timed individually.
These are page touches, including resident hits. A zero percentile means
the guest clock could not distinguish the samples. The start time is
guest monotonic time at program entry after boot and shell startup.
The shutdown counts measure successful 4 KiB swap transfers. They exclude
filesystem metadata, cache writes and the old file initialization.

### Release results with disk swap enabled

The same static i386 binary ran on fresh copies of the old and new AFS
disks. Values are before → after. For repeated boots take the median of
each column, including the per-boot percentiles. Transfer counts below
are pages out / pages in. The 64 MiB workload fit after cache reclaim.
The separate `swap_test` grows with free RAM and cache size so that it
must still exercise real disk I/O.

| RAM / CPUs | Boots per build | Start, ms | Write, ms | Reverse read, ms | Pages out / in |
| --- | ---: | ---: | ---: | ---: | ---: |
| 64 MiB / 1 | 1 | 2646 → 1393 | 1193 → 470 | 1517 → 19 | 4097 / 2030 → 0 / 0 |
| 64 MiB / 2 | 3 | 3183 → 1394 | 2211 → 1387 | 1810 → 19 | 3926 / 1964 → 0 / 0 |
| 96 MiB / 2 | 3 | 3314 → 1385 | 3042 → 2182 | 1873 → 104 | 4172 / 2102 → 250 / 160 |
| 96 MiB / 4 | 3 | 7166 → 2043 | 6448 → 5401 | 2611 → 172 | 4110 / 2068 → 296 / 216 |
| 512 MiB / 2 | 1 | 3224 → 1395 | 13811 → 12812 | 2714 → 1269 | 5784 / 2902 → 2540 / 1448 |

| RAM / CPUs | Write p50 / p95 / p99, µs | Read p50 / p95 / p99, µs |
| --- | --- | --- |
| 64 MiB / 1 | 0 / 1003 / 1086 → 0 / 215 / 944 | 430 / 1058 / 1099 → 0 / 0 / 0 |
| 64 MiB / 2 | 344 / 1039 / 1106 → 0 / 764 / 1031 | 867 / 1096 / 1780 → 0 / 0 / 0 |
| 96 MiB / 2 | 355 / 1039 / 1103 → 0 / 794 / 1027 | 888 / 1090 / 1190 → 0 / 0 / 1004 |
| 96 MiB / 4 | 853 / 1145 / 1752 → 0 / 1020 / 1310 | 966 / 1987 / 2169 → 0 / 420 / 1042 |
| 512 MiB / 2 | 519 / 1055 / 1585 → 0 / 762 / 1036 | 962 / 1130 / 2969 → 0 / 1079 / 1615 |

On the 96 MiB two-CPU guest the initial free count rose from 19,798 to
21,009 pages and cache use fell from 7.91 to 3.54 MiB. After unmapping,
free pages rose from 20,013 to 21,666. Summing median page-outs and
page-ins gives about 24.51 → 1.60 MiB of swap traffic. The three
new read p99 values were 931, 1,004 and 2,695 µs. Four-CPU write p99
ranged from 1,219 to 3,222 µs before and 1,118 to 1,908 µs after.
All 22 benchmark disks passed the offline AFS check. Scheduling noise and
the number of resident hits make isolated tail samples particularly
variable. Repeat on the same host before treating them as a budget.

An intermediate 512 MiB trial with sequential read-ahead read 3,536 pages
versus 2,377 without it. Read p99 increased from 3,558 to 4,010 µs.
The final implementation reads only requested pages. It limits a
foreground fallback to one page and cuts an active refill short when
a read needs the disk.

### Correctness under pressure

The revised 96 MiB `swap_test` maps the initial free pages plus the
block cache size and another 128 pages. It verified every word in
reverse order. Release reported 1,344 out and 737 in. The two-CPU
KASAN test reported 1,136 out and 680 in. The test also checks that
user code cannot reserve swap blocks on its own unlinked file and
that a write beyond EOF still leaves a zero-filled gap.

The test-only build forces a failed multi-page write, then fills all
16,383 slots on a guest with enough RAM to avoid automatic reclaim.
It checks `ENOSPC` and the contents of the page that could not be
evicted, samples restored pages across the file, reuses a slot and
verifies that unmap releases all remaining slots. That isolates slot
exhaustion from simultaneous exhaustion of physical RAM. It passed on
two and four CPUs under KASAN. The normal Debug build passed again with
the test interface removed.

### Drawing during reclaim

One 96 MiB, two-CPU disk boot per build ran the same `drawbench` and
`swapbench` binaries together on the application server. Both disks
passed the offline AFS check. The memory workload took 23.50 → 5.04 s.
Swap transfers fell from 25,196 out / 20,009 in to 5,387 out / 3,951 in.
The eight drawing rounds together took 25.86 → 4.88 s, including the
first round. The old kernel spent 22.10 s in that round's move and
redraw batch. The new one took 0.37 s.

The other seven rounds together took 3.44 → 4.12 s. The old memory
workload had already finished by then, while the new drawing rounds
overlapped the memory workload through round four. This run measures
completion and stalls under contention. It cannot isolate rendering
speed or predict video frame delivery.

### Cost with swap off

The direct-boot `vmbench` comparison above was repeated, alternating
the stage 3 and stage 4 kernels on each of three pairs of boots. The
userland, modules and benchmark binary were shared. Medians of the 21
measured rounds per kernel are in milliseconds.

| Batch | Stage 3 | Stage 4 | Change |
| --- | ---: | ---: | ---: |
| Map and first writes | 191.569 | 192.668 | +0.57% |
| Resident writes | 282.738 | 271.988 | −3.80% |
| Protection changes and writes | 57.105 | 55.018 | −3.65% |
| Fork and private writes | 208.344 | 207.044 | −0.62% |

GNU `size` on the Release kernel rose from 1,064,721 to 1,067,589
bytes (+0.27%). With swap on, the new allocations include the 32 KiB
staging buffer, one thread with a 20 KiB Release kernel stack, a
semaphore and four extra bytes per extent. The 64 KiB reference table
was already present in stage 3. There is no new allocation per page.

### Work still to measure

- [ ] Measure the tradeoff between reclaiming more cold file data and
  the cost of rereading it with several applications running.
- [ ] Measure lock hold time, scan length, refaults and wakeups under
  contention. Compare a list of eligible frames if scanning dominates.
  Waiters currently share a completion queue.
- [ ] Measure video playback and games with real presentation deadlines,
  sustained desktop and file activity, application launch and recovery.
  Record frame time percentiles and missed frames. The drawing workload
  exercises the application server without establishing a frame rate.
- [ ] Repeat on physical storage, including fragmented and nearly full
  volumes. Check the full desktop budgets alongside fault latency.

Compressed memory is a later design decision. Keep its CPU, memory
and latency measurements separate from the disk-only baseline.
