# Stage 3L — decoder stalls and audio continuity

## 3L.1 — what stalled

On VirtualBox SSE2 one H.264 buffer request during 1080p30 playback took
202.3 ms. The calling codec thread used 198.1 ms of CPU, reported no
sleeps and the guest took 767 page faults. At 1080p60 one took 248.1 ms
with 784 guest faults. A long packet submission can include an entirely
different thread doing that work. File read time alone missed it.

The off-image trace now splits buffer requests, video packet submission
and waits for a picture at the first audio resume request. The buffer
and submission phases use the start of the operation. It also measures
time inside each audio write, between writes and waiting for decoded
audio. The trace adds clock and system calls and is separate from the
normal pacing benchmark.

## 3L.2 and 3L.5 — pay for new planes once

FFmpeg 9.1 already pools video planes. On a pool miss its zero-filled
allocator can fault once per page. A private zero-page write can invalidate
translations across CPUs just as the first bitmap write did in
[Stage 3K](playback-reliability.md).

An off-image experiment with eagerly allocated areas reduced the longest
in-play buffer acquisition on the same SSE2 guest to 21.9 ms at 30 fps
and 2.9 ms at 60 fps. On i686 the respective times went from 200.3 and
248.1 ms to 23.3 and 2.0 ms. This justified a kernel change. The installed
player uses ordinary pageable memory.

- The shared playback library intercepts FFmpeg's pool creation at link
  time. Only pools requesting the zero-filled allocator for 128 KiB to
  4 MiB use private anonymous mmap with MAP_POPULATE. The library falls
  back to FFmpeg allocation if mapping fails. FFmpeg still owns the
  layout, reuse, lifetime and codec selection. A released plane is
  unmapped when the pool frees its backing storage. The fixed-address
  reference retains the upstream allocator.
- The kernel honors the hint on fresh private anonymous read/write
  mappings up to 4 MiB when there is room above the swap reserve. It
  clears pages and invalidates translations in one batch. The mapping
  remains unlocked and eligible for reclaim. Remaining pages use ordinary
  demand allocation if memory runs short. MAP_NONBLOCK skips eager
  allocation. The ELF loader, ordinary mmap and file mappings keep their
  previous behavior.

## 3L.3 — worker priority

The video packet worker had nice 5 while FFmpeg's helpers had nice 0.
The opening thread created them before the packet worker existed. Split
video now opens the codec on the existing worker after setting its
priority. The caller waits for the open result. Seeking reuses the codec.

VirtualBox confirmed nice 5 for both video roles. The normal user
test drops supplementary groups and runs the player as UID/GID 1000.
The audio decoder and feeder ran at nice 0, the private mixer at −10.
All four unprivileged 1080p cases across i686 and SSE2 completed without
a reported gap. This does not require granting the player permission
to raise its own priority. The privileged diagnostic player used −10
for audio.

One thread can help these particular clips. In a warm VirtualBox
comparison with eager planes the single-thread i686 and SSE2 runs showed
593 and 595 of 600 pictures at 1080p60. Two threads showed 586 and 579.
The comparison ran in a fixed order and other runs varied. Keep the
CPU-based default capped at four. A forced single thread would limit
harder material and the gains in this comparison were small.

## 3L.4 — audio periods

The resampler used to submit about 470 frames at a time for 48 to
44.1 kHz conversion. Each submission needs a synchronous mixer command.
Keep the remainder in the existing conversion buffer and send complete
periods, flushing the tail at a gap or end of stream. Seek and recovery
start with fresh local state. Direct stereo S16 bypass remains intact.

On the ten-second VirtualBox AAC test, the count fell from 939 writes
(all partial) to 862 (one partial), for the same 441,000 frames. There is
at most one unfinished period of local data. The manual stress check
alternates 512, 256 and 128 frame periods and verifies all 88,200 frames,
the terminal partial write and the 512-frame write count.

A diagnostic refill at three periods instead of two showed 589 of 600
pictures on both profiles at 1080p60. The ordinary setting showed 586
and 581. Neither run had a device gap in that case. The results did
not establish a repeatable improvement worth adding a period of output
latency. Keep the existing mixer and HDA deadlines. A scheduling stall
can still outlast the queued samples.

## 3L.6 — manual comparisons

Compared with `7dba51147`, 2027-01-01. Same two-vCPU 512 MiB guests
and ten-second H.264/AAC fixtures. The two profiles ran together,
one hypervisor at a time. A build overlapped the last cases in the
first VirtualBox baseline, so both baseline profiles were rerun without
a build. Results below use that replacement. Hyper-V uses the 48 kHz
timed sink at 102% speed. VirtualBox uses 44.1 kHz HDA with the host
null backend and VBoxVGA at 1920×1080. QEMU uses TCG, standard VGA and
48 kHz HDA to WAV. These tests cannot establish audible continuity
or physical speaker delay.

Each cell shows before → after. CPU covers both guest CPUs. First
measures time to first picture. Intervals end at appserver completion.
The 640×360 window plays 720p60. Full 720p60 scales up on VirtualBox.
Both 1080p cases are native. Input counts are 600 at 60 fps and 300 at
30 fps. QEMU showed too few pictures for useful percentiles.

| Guest | Case | Shown | CPU % | First ms | Interval p99 ms | Gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | Window | 600 → 600 | 13.97 → 13.66 | 84.0 → 67.0 | 17.04 → 17.08 | 0 → 0 |
| Hyper-V i686 | 720p60 | 600 → 600 | 15.85 → 14.94 | 39.0 → 28.0 | 17.64 → 17.42 | 0 → 0 |
| Hyper-V i686 | 1080p30 | 300 → 300 | 17.10 → 16.91 | 63.0 → 46.0 | 33.69 → 33.76 | 0 → 0 |
| Hyper-V i686 | 1080p60 | 600 → 600 | 31.94 → 31.51 | 83.0 → 52.0 | 17.86 → 18.09 | 0 → 0 |
| Hyper-V SSE2 | Window | 600 → 600 | 11.76 → 11.44 | 83.0 → 73.0 | 17.14 → 17.23 | 0 → 0 |
| Hyper-V SSE2 | 720p60 | 600 → 600 | 14.40 → 13.38 | 36.1 → 31.0 | 17.72 → 17.43 | 0 → 0 |
| Hyper-V SSE2 | 1080p30 | 300 → 300 | 15.63 → 15.31 | 65.0 → 42.0 | 33.68 → 33.67 | 0 → 0 |
| Hyper-V SSE2 | 1080p60 | 600 → 600 | 28.58 → 27.96 | 76.0 → 48.0 | 17.66 → 17.68 | 0 → 0 |
| VirtualBox i686 | Window | 600 → 600 | 31.04 → 28.77 | 1592.7 → 975.3 | 21.84 → 21.80 | 0 → 0 |
| VirtualBox i686 | 720p60 | 584 → 597 | 31.31 → 28.11 | 711.9 → 337.7 | 28.80 → 22.69 | 0 → 1 |
| VirtualBox i686 | 1080p30 | 256 → 293 | 41.68 → 32.71 | 1135.6 → 549.8 | 209.23 → 68.68 | 1 → 0 |
| VirtualBox i686 | 1080p60 | 532 → 581 | 46.06 → 41.63 | 1020.1 → 466.2 | 25.90 → 25.10 | 0 → 0 |
| VirtualBox SSE2 | Window | 568 → 600 | 30.01 → 26.83 | 1156.9 → 887.5 | 20.96 → 21.90 | 0 → 0 |
| VirtualBox SSE2 | 720p60 | 585 → 599 | 29.91 → 26.88 | 643.6 → 382.5 | 21.94 → 21.38 | 1 → 0 |
| VirtualBox SSE2 | 1080p30 | 268 → 297 | 38.15 → 30.09 | 1327.8 → 535.0 | 222.72 → 73.80 | 0 → 0 |
| VirtualBox SSE2 | 1080p60 | 537 → 581 | 42.40 → 38.89 | 1022.5 → 503.9 | 33.80 → 23.85 | 0 → 0 |
| QEMU i686 | Window | 2 → 2 | 89.40 → 87.91 | 730.7 → 634.1 | — | 0 → 0 |
| QEMU i686 | 720p60 | 1 → 1 | 89.82 → 88.63 | 372.1 → 309.2 | — | 0 → 0 |
| QEMU i686 | 1080p30 | 1 → 1 | 82.57 → 82.55 | 574.7 → 470.9 | — | 0 → 0 |
| QEMU i686 | 1080p60 | 1 → 1 | 86.34 → 83.85 | 619.3 → 844.6 | — | 0 → 0 |
| QEMU SSE2 | Window | 4 → 2 | 88.41 → 88.07 | 702.5 → 651.5 | — | 0 → 0 |
| QEMU SSE2 | 720p60 | 1 → 1 | 89.18 → 88.74 | 354.9 → 305.1 | — | 0 → 0 |
| QEMU SSE2 | 1080p30 | 1 → 1 | 82.65 → 83.16 | 512.9 → 523.8 | — | 0 → 0 |
| QEMU SSE2 | 1080p60 | 1 → 1 | 86.10 → 84.04 | 584.7 → 669.2 | — | 0 → 1 |

### Mixer CPU %

Medians of three one-second trials. First five columns use 512-frame
periods at the indicated client count. Last two use one client with
shorter periods. Gaps sum all 21 shared-stream trials per profile.
Production mixer code and output deadlines are unchanged.

| Guest | 1 | 2 | 4 | 8 | 16 | 256 | 128 | Gaps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 0.35 → 0.37 | 0.48 → 0.48 | 0.61 → 0.62 | 0.88 → 0.89 | 1.56 → 1.54 | 0.46 → 0.46 | 0.66 → 0.66 | 0 → 0 |
| Hyper-V SSE2 | 0.37 → 0.37 | 0.48 → 0.49 | 0.64 → 0.64 | 0.92 → 0.93 | 1.70 → 1.63 | 0.48 → 0.46 | 0.69 → 0.71 | 0 → 0 |
| VirtualBox i686 | 3.19 → 3.28 | 5.56 → 4.79 | 8.39 → 7.33 | 11.67 → 11.77 | 16.46 → 16.76 | 6.56 → 5.71 | 11.72 → 10.79 | 0 → 0 |
| VirtualBox SSE2 | 3.49 → 3.91 | 5.09 → 5.43 | 8.07 → 8.27 | 10.96 → 12.52 | 15.98 → 16.63 | 6.09 → 5.50 | 12.23 → 10.62 | 0 → 0 |
| QEMU i686 | 3.30 → 3.40 | 5.27 → 5.10 | 8.38 → 8.23 | 13.32 → 12.98 | 21.26 → 20.82 | 5.77 → 5.90 | 10.90 → 10.90 | 0 → 0 |
| QEMU SSE2 | 3.98 → 3.66 | 5.97 → 5.71 | 8.77 → 8.80 | 14.29 → 14.36 | 24.16 → 24.03 | 6.52 → 6.49 | 12.25 → 11.96 | 1 → 0 |

### Reading the results

Hyper-V delivered every picture in both builds. At 1080p60 time to
first picture fell by 31 ms on i686 and 28 ms on SSE2, with a small
drop in CPU use. On VirtualBox 1080p60 startup took about half as long
and both profiles showed 581 pictures. At 1080p30 the 99th percentile
interval dropped by about two thirds on both profiles. It still spans
more than two frame times. In separate instrumented runs, the longest
in-play 1080p30 buffer calls took 24.4 ms on i686 and 26.0 ms on SSE2.
An initial 1080p60 packet submission still took 215.1 ms on i686.

VirtualBox reported two device gaps before and one after. The remaining
gap was in scaled i686 720p60, with zero client starvation or empty stops.
All ten seconds of samples were accounted for. The ordinary benchmark
does not trace the cause of an individual gap. None of the 24 separate
diagnostic cases reported a gap, though a loaded one-thread VirtualBox
SSE2 experiment had one at 1080p60. Short runs cannot establish the
frequency of rare interruptions. The one-second mixer measurements also
vary, including higher 512-frame CPU use on VirtualBox SSE2. Check these
again over longer runs before drawing conclusions about mixer cost.
At 128 frames VirtualBox still spent over 10% of both CPUs on one client.

QEMU TCG showed one picture per 1080p case. The SSE2 1080p60 device
gap did not recur in a second pair of boots running only pacecheck.
In that repeat, 1080p60 startup changed from 578 to 587 ms on i686 and
627 to 596 ms on SSE2. **Completion under overload got slower.** The
ten-second 1080p60 case went from 17.6 to 20.5 seconds on i686 and
17.2 to 20.1 seconds on SSE2. In the repeat it went from 19.7 to 23.8
and 16.9 to 23.3 seconds respectively. All runs delivered the expected
480,000 audio frames. Investigate how long late video work continues
after audio finishes, including on slow physical CPUs. This timing
alone cannot distinguish worker scheduling from decoding costs.

### Checks and cost

- All 27 targeted CTest cases passed, 15 on i686 and 12 on SSE2.
  Coverage included fork, protection and resize of populated mappings,
  a live 512 KiB mapping under swap pressure, memory, signals, bitmap
  access, instruction checks, CPU state and system images. The i686 set
  also exercised x87-only, Pentium II and Pentium III guests.
- Both QEMU format runs passed the shared and fixed-address reference
  checks, including pixel comparisons and seeks. MediaPlayer passed
  replacement, controls and reopening. The known MP2 seek messages are
  described in [the format notes](playback-formats.md).
- Short QEMU and release-count Hyper-V and VirtualBox checks passed on
  both builds. These covered 1,056 resampling sessions in total, events,
  transitions and device recovery on both HDA guests. The first
  VirtualBox release launch failed attaching storage before boot.
  Both profiles were rerun with fresh output directories. The earlier
  VirtualBox SIGFPE did not recur. Its cause is still open in item 203.
- Kernel size grew from 690,036 to 690,404 bytes. The i686 root and ISO
  stayed at 31,347,601 and 32,579,584 bytes. The SSE2 root and ISO each
  grew by 4,096 bytes to 33,079,517 and 34,312,192. All deterministic
  budgets passed. Sampled peak system memory in native VirtualBox cases
  increased by at most 268 KiB. No new production thread, service,
  dependency or extra picture queue was required.

### How to reproduce

Follow the [3K procedure](playback-reliability.md#how-to-reproduce)
for both builds using the short fixtures and separate disposable disks.
Run `pacing` for QEMU and `pacing-vhd` for the other guests. Use the
`bench` mode for the tables and `short` or `release` for diagnostics.
Run `sh tools/benchmark-video.sh "$build" "$samples" formats` with
the [format fixtures](playback-formats.md) for codec and player checks.
All timing runs and diagnostic programs remain outside normal CI.

For individual experiments, start appserver in the disposable pacing
guest and run these as root from its shell. Use `--trace-timed` on
Hyper-V. Only the first command drops player privileges. Omit
`PACE_HD` for the standard four cases required by the host verifier.

```sh
PACE_HD=1 PACE_USER=1 /boot/mixtrace --trace
PACE_HD=1 PACE_THREADS=1 /boot/mixtrace --trace
PACE_HD=1 PACE_EARLY=1 /boot/mixtrace --trace
```

The `latency` line reports nice values for the packet worker, codec,
audio decoder and feeder in that order. Metrics use
`count/total_ms/peak_ms@end_ms` relative to open. Buffer, submission
and write spans append the peak call's thread CPU time in ms, guest-wide
fault delta and voluntary context switch delta. Wall time less CPU time
includes waits, scheduling and host pauses. To locate the last observed
gap, subtract `start_us` from the mixer's `gap_at_us` when nonzero.
`push_age_us` gives the age of the last push at that observation.
