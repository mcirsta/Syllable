# Disk swap and the work left for stage 4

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

The initial policy tries one eviction on a user fault below 512 free pages
(2 MiB). It scans from a saved position and gives accessed pages a second
chance. AFS zero-fills the file on setup. The kernel flushes the runs and
asks the cache to release growth above 4 MiB before allowing page I/O.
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

## Stage 4 checklist

- [ ] Measure time to shell, free RAM, cache size and traffic during file
  setup. Investigate reserving extents without polluting the cache. Keep
  the private file and never expose old file contents.
- [ ] Reclaim cold cache pages before writing anonymous pages. Measure
  the point where rereading files costs more than paging idle memory.
- [ ] Try low and high watermarks that scale with RAM. Wake a worker on
  pressure, let it sleep once the reserve recovers and keep a bounded
  synchronous fallback. Keep swap-off boots free of worker and slot costs.
- [ ] Bound time under the area table lock. Compare the current scan with
  a list of eligible pages. Measure scan length, time holding the lock,
  refaults and metadata bytes per page. Avoid whole-system scans on faults.
- [ ] Measure batching adjacent pages, indexing fragmented file extents
  and waking just the affected waiters. Preserve the CPU invalidation,
  permission, lifetime and error guarantees above.
- [ ] Repeat at 64, 96 and 512 MiB with one, two and four CPUs. Include
  a desktop under load, video playback, games, concurrent file I/O, fork,
  application launch and swap exhaustion. Record throughput, median and
  95th/99th percentile fault and frame times, dropped frames, disk bytes
  and recovery after pressure. Check shutdown and the AFS image afterward.
- [ ] Repeat the default-off comparison and the project budgets on an
  idle host. A regression over 5% needs explicit owner acceptance.

Compressed memory is a later design decision. Keep its CPU, memory
and latency measurements separate from the disk-only baseline.
