# Stage 3N — audio continuity and video startup

## 3N.1 — first writes to the shared ring

The producer now clears its existing 16 KiB PCM ring when it opens a
shared stream. A first write can otherwise allocate a page and update
both mappings during playback. Preparing the four pages in the client
keeps that work out of the mixer's event loop. There is no new buffer,
pinning, background work or change in the period or queue depth.

A prior VirtualBox SSE2 trace caught a 60.68 ms copy into the third
page while the device drained all 1,536 frames. The mixer saw the gap
24.86 ms before the copy returned. Touching one sample per page at open
in a separate experiment took at most 1.09 ms across eight prepared
opens. It reduced gaps from two in eight ordinary clips to zero in
eight prepared clips. That small sample cannot establish a failure rate.

## 3N.2 — mixer and HDA service

The mixer calculates its next positive wait from the age of the device
position, including time spent publishing status and replying to clients.
An expired timeout still refreshes the position after checking the sockets.
The previous loop could wait a full additional period on stale information.

The private trace records the last gap's device advance, time between the
previous observation and poll, requested wait and excess time on return.
A negative excess indicates an early wake. A missing poll is marked by
−1 for the wait. The optional HDA trace reports the guest timestamp,
preceding interrupt interval and frames retired on the last underrun.
It prints on clear, outside the interrupt handler. Times use the guest
monotonic clock. Service time cannot separate host scheduling, guest
scheduling and device emulation.

In the VirtualBox trial below both gaps had a complete contribution
ready. Each last observation showed 1,536 frames (34.83 ms). The i686
mixer returned 21.85 ms beyond an 11.61 ms timeout. The kernel recorded
the underrun at 14,326,568 µs, the same time as the mixer's observation.
On SSE2 the loop exceeded the requested wait by 21.34 ms. HDA recorded
60,069,024 µs, 1.01 ms before the mixer observed the gap. These trials
measured from the start of the loop after sampling. The final probe
timestamps the wait immediately around ppoll. The last IRQ intervals
were 1.91 and 12.04 ms respectively. The virtual device can consume
several fragments between position samples. Increasing permanent queue
depth would raise control latency for every stream.

## 3N.3 — bounded video pre-roll

The manual trace can wait for up to two additional decoded pictures
after converting the first and before resuming the audio clock. It
uses the existing queue and condition variable with an 80 ms timeout,
and stops waiting at EOF or cancellation. Normal playback keeps its
existing start policy.

Two VirtualBox guests ran native 1080p30 and 1080p60 in each of four
passes, alternating ordinary, pre-roll, pre-roll and ordinary. Each
pair below follows run order within a mode. The first ordinary pass
includes cold startup. Timing probes and HDA diagnostics were active.

| Guest | FPS | Ordinary shown | Pre-roll shown | Wait ms | Ordinary first ms | Pre-roll first ms |
| --- | ---: | --- | --- | --- | --- | --- |
| i686 | 30 | 296, 300 | 300, 300 | 13.8, 80.7 | 1320, 712 | 763, 751 |
| i686 | 60 | 578, 579 | 586, 592 | 67.7, 66.8 | 520, 524 | 598, 603 |
| SSE2 | 30 | 295, 300 | 300, 300 | 80.7, 25.9 | 1284, 600 | 810, 763 |
| SSE2 | 60 | 579, 589 | 588, 589 | 53.0, 80.7 | 535, 541 | 583, 598 |

The 60 fps clips gained 30 displayed pictures across four runs out of
2,400 possible. Every first picture arrived more than 5% later than
either corresponding ordinary run on the same build. Both warm ordinary
30 fps runs already displayed all 300 pictures. Keep this experiment
off the installed path.

## 3N.4 — reading the pacing results

The manual benchmark retains whole-clip statistics. A new phases line
splits intervals by their start time relative to the first completed
presentation. The first second includes an interval crossing the boundary.
Slow means longer than 1.5 frame periods. Startup reports the maximum.
Steady playback reports p50/p95/p99 when there are samples. Intervals
measure completion of appserver Sync, not physical scanout. A one-picture
run has zero intervals. In the initial alternating i686 comparison of
3L and 3M, all 14 intervals over 50 ms ended within 381 ms. Whole-clip
p99 at 30 fps is very sensitive to the third longest interval.

## 3N.5 — before and after

Baseline d4e6f5e65 and the final build used the same updated manual
timing code from d4199c504. Both CPU profiles ran together,
one hypervisor at a time,
with two vCPUs and 512 MiB per guest. Ten-second H.264/AAC clips used a
640×360 window for the first 720p60 case and full screen for the rest.
Hyper-V used a timed mixer, VirtualBox HDA used null host output and
QEMU TCG used emulated HDA. QEMU measures overload recovery and audio
progress. There are too few pictures to compare its steady percentiles.

| Guest | Case | Shown | CPU % | First ms | Total ms | Slow early | Slow later | Steady p99 ms | Gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | Window | 600 → 600 | 17.27 → 15.43 | 98.0 → 83.1 | 9912.9 → 9897.8 | 0 → 0 | 0 → 0 | 17.30 → 17.23 | 0 → 0 |
| Hyper-V i686 | 720p60 | 600 → 600 | 21.00 → 17.73 | 37.0 → 29.8 | 9851.4 → 9846.6 | 0 → 0 | 0 → 0 | 18.01 → 18.12 | 0 → 0 |
| Hyper-V i686 | 1080p30 | 300 → 300 | 18.22 → 17.90 | 48.0 → 44.0 | 9864.4 → 9859.8 | 0 → 0 | 0 → 0 | 34.30 → 33.85 | 0 → 0 |
| Hyper-V i686 | 1080p60 | 600 → 600 | 35.89 → 33.62 | 55.0 → 54.0 | 9868.4 → 9868.8 | 0 → 0 | 0 → 0 | 17.87 → 17.96 | 0 → 0 |
| Hyper-V SSE2 | Window | 600 → 600 | 14.74 → 13.30 | 79.0 → 68.0 | 9893.7 → 9882.8 | 0 → 0 | 0 → 0 | 17.31 → 17.18 | 0 → 0 |
| Hyper-V SSE2 | 720p60 | 600 → 600 | 18.61 → 16.04 | 30.0 → 27.0 | 9844.6 → 9841.8 | 0 → 0 | 0 → 0 | 18.28 → 18.02 | 0 → 0 |
| Hyper-V SSE2 | 1080p30 | 300 → 300 | 16.53 → 16.52 | 47.0 → 48.0 | 9862.6 → 9862.8 | 0 → 0 | 0 → 0 | 33.93 → 34.35 | 0 → 0 |
| Hyper-V SSE2 | 1080p60 | 600 → 600 | 32.18 → 29.61 | 54.0 → 46.0 | 9868.6 → 9862.8 | 0 → 0 | 0 → 0 | 17.98 → 17.98 | 0 → 0 |
| VirtualBox i686 | Window | 591 → 593 | 29.93 → 30.06 | 882.6 → 922.5 | 10980.6 → 11019.0 | 1 → 3 | 0 → 1 | 21.00 → 21.80 | 0 → 0 |
| VirtualBox i686 | 720p60 | 600 → 592 | 31.47 → 30.13 | 370.6 → 370.6 | 10542.3 → 10462.2 | 2 → 2 | 1 → 0 | 21.95 → 21.93 | 0 → 0 |
| VirtualBox i686 | 1080p30 | 296 → 292 | 33.38 → 33.21 | 618.7 → 542.9 | 10832.2 → 10655.3 | 3 → 2 | 0 → 0 | 41.98 → 42.68 | 1 → 0 |
| VirtualBox i686 | 1080p60 | 580 → 581 | 43.97 → 42.66 | 531.8 → 495.1 | 10635.9 → 10595.3 | 2 → 3 | 1 → 2 | 23.86 → 23.85 | 0 → 0 |
| VirtualBox SSE2 | Window | 598 → 595 | 27.85 → 28.22 | 952.1 → 963.5 | 11055.6 → 11060.4 | 1 → 2 | 0 → 0 | 20.87 → 21.00 | 0 → 0 |
| VirtualBox SSE2 | 720p60 | 594 → 600 | 30.95 → 28.47 | 363.7 → 380.6 | 10467.1 → 10475.7 | 3 → 1 | 0 → 0 | 21.97 → 21.20 | 0 → 0 |
| VirtualBox SSE2 | 1080p30 | 294 → 297 | 32.06 → 31.84 | 696.3 → 641.6 | 10804.9 → 10754.4 | 4 → 3 | 0 → 0 | 42.76 → 40.64 | 0 → 1 |
| VirtualBox SSE2 | 1080p60 | 589 → 581 | 38.26 → 39.79 | 513.1 → 531.0 | 10654.5 → 10643.0 | 4 → 3 | 0 → 1 | 22.93 → 23.99 | 0 → 0 |
| QEMU i686 | Window | 2 → 2 | 88.78 → 87.72 | 672.8 → 665.4 | 10725.9 → 10742.5 | 1 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 720p60 | 1 → 1 | 88.49 → 90.00 | 333.1 → 405.8 | 10403.5 → 10461.6 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p30 | 1 → 1 | 84.82 → 83.98 | 423.5 → 430.5 | 10454.3 → 10463.6 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p60 | 1 → 1 | 87.76 → 89.55 | 496.7 → 476.1 | 10552.5 → 10598.3 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | Window | 1 → 1 | 89.26 → 89.42 | 656.9 → 643.9 | 10743.4 → 10717.6 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 720p60 | 1 → 1 | 89.02 → 89.00 | 286.9 → 393.7 | 10316.0 → 10454.0 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p30 | 1 → 1 | 83.80 → 84.72 | 431.2 → 445.0 | 10482.7 → 10511.4 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p60 | 1 → 1 | 87.22 → 88.70 | 491.3 → 549.0 | 10618.4 → 10601.9 | 0 → 0 | 0 → 0 | — | 0 → 0 |

### Mixer CPU %

Medians of three one-second trials. First five columns use 512-frame
periods at the indicated client count. Last two use one client with
shorter periods. Gaps sum all 21 shared-stream trials per profile.

| Guest | 1 | 2 | 4 | 8 | 16 | 256 | 128 | Gaps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 0.40 → 0.38 | 0.54 → 0.51 | 0.82 → 0.62 | 1.19 → 0.95 | 1.92 → 1.67 | 0.55 → 0.48 | 0.82 → 0.74 | 0 → 0 |
| Hyper-V SSE2 | 0.42 → 0.37 | 0.62 → 0.49 | 0.83 → 0.69 | 1.16 → 1.01 | 2.05 → 1.76 | 0.57 → 0.53 | 0.84 → 0.76 | 0 → 0 |
| VirtualBox i686 | 3.32 → 3.46 | 4.91 → 5.22 | 8.44 → 7.99 | 11.28 → 11.24 | 17.05 → 15.69 | 6.77 → 6.29 | 13.32 → 12.37 | 0 → 0 |
| VirtualBox SSE2 | 3.87 → 3.27 | 5.75 → 5.29 | 7.55 → 8.04 | 11.25 → 10.84 | 16.49 → 15.58 | 6.10 → 6.73 | 12.62 → 12.26 | 0 → 0 |
| QEMU i686 | 4.85 → 3.65 | 7.27 → 5.75 | 10.25 → 8.44 | 15.31 → 13.37 | 28.92 → 22.21 | 8.15 → 6.27 | 13.52 → 11.62 | 0 → 0 |
| QEMU SSE2 | 6.05 → 4.12 | 8.01 → 6.53 | 11.14 → 9.26 | 18.75 → 15.32 | 33.14 → 25.04 | 9.21 → 7.34 | 16.45 → 13.25 | 0 → 0 |

### Interpretation and checks

All 48 comparison clips delivered the expected frame count for audio.
Hyper-V displayed all 4,200 pictures on each revision without a slow
interval. A diagnostic build overlapped part of the Hyper-V baseline,
so treat the lower CPU numbers cautiously. QEMU finished each case in
roughly the same time with zero device underruns, but displayed only
one or two pictures per clip. The one-second mixer trials reported no
gaps at any client count on any hypervisor.

VirtualBox reported one HDA gap before and one after, both at 1080p30.
The affected build changed from i686 to SSE2. Both builds had zero
steady intervals over 50 ms in this case on both revisions. The i686
steady p99 changed from 41.98 to 42.68 ms. These runs do not establish
a general cure for underruns or an improvement in the renderer.

The short checks exercised both CPU profiles on each hypervisor,
including resampling, recovery from late video, seeking, transitions,
audio progress in the background, playlist and tail handling, isolated
starvation, and mixer replacement on HDA guests. The final VirtualBox
diagnostics under load saw three device gaps with PCM ready. One had
a poll overrun of 14.76 ms. Two were detected without an intervening
blocking poll, including a 40.85 ms interval between observations.

QEMU timed out twice on each build waiting for a newly displayed
resized frame after starting a second player. The first run overlapped
other checks. The isolated transition passed on both revisions. The
full baseline and subsequent full final runs also passed with the same
eight-second assertion. The intermittent failure remains in item 203.

All 15 selected i686 and 12 SSE2 CTests passed, including hardware,
memory, image, CPU state and instruction checks. All 22 deterministic
size checks passed. The installed libaudio grew by four bytes on each
build. The mixer executable, HDA module and ISO sizes were unchanged.
The root trees measured 31,359,901 bytes on i686 and 33,087,721 on
SSE2. No new dependency or CI benchmark was added.

### Same-boot repeats

Temporary test guests alternated the baseline and final mixer sources
with their respective audio libraries. A private HDA mixer ran at the
same priority on both versions. The player loaded the same playback
binaries, which were byte-identical across the two images on each
profile. The release HDA modules were also byte-identical.

On VirtualBox the order was baseline, final, final, baseline. At
1080p30 the two i686 runs per version showed 594 → 588 pictures and
the two SSE2 runs showed 597 → 589. There was one device gap on the
baseline SSE2 build and none after. The first run of each boot was cold.
A further repeat confirmed the pre-roll switch on the final trace builds.

I repeated the three mixer cases that had increased by over 5% in one
or both main comparisons on VirtualBox. The i686 two-client result
moved from 5.65% to 5.74% CPU. SSE2 four-client CPU moved from 7.13%
to 7.29% and SSE2 single-client 256-frame CPU from 6.04% to 5.70%.
The SSE2 two-client repeat went in the other direction from the main
comparison, 5.14% to 5.65%. These short trials are noisy.

QEMU's fullscreen 720p60 startup was slower on both profiles in the
main comparison. I repeated that case in two fresh boots per profile,
first in the same order as the VirtualBox repeat and then in reverse.
The first invocation in each boot was the fastest regardless of version.
Median first-frame time over four runs per version moved from 903.45
to 919.90 ms on i686 (+1.8%) and 847.90 to 868.70 ms on SSE2 (+2.5%).
All 16 runs delivered 480,000 samples per channel with zero device gaps.
These repeats launched a fresh player per clip. The main comparison
switched resolutions within one player, so its absolute times differ.

## Reproduce outside CI

For the baseline benchmark apply only the manual probe commit
`d4199c504` to `d4e6f5e65`. Use the final tree for diagnostic checks.
Use the [Stage 3M manual commands](playback-overload.md#reproduce) for
both CPU profiles. Use a fresh guest for each mode and preserve the
two serial logs. Normal CTest and CI do not run these benchmarks.

In a disposable pacing image with appserver running, compare the ordinary
and pre-roll probes in both orders. The private mixer below requires HDA.
Use `--trace-timed` on Hyper-V. Run the HD-only commands separately
from the host verifier, which expects all four cases.

```sh
PACE_HD=1 /boot/mixtrace --trace
PACE_HD=1 PACE_PRIME=1 /boot/mixtrace --trace
```

For interrupt correlation configure a separate diagnostic build with
`-DSYLLABLE_HDA_TIMINGS=ON`. Match the last gap in the stream's
refills line to the HDA gap timestamp on the kernel console. The
isolated starvation check deliberately drains the device. Exclude that
event from playback counts. Turn the option off for comparisons.
