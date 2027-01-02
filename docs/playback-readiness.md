# Stage 3R — playback reliability

The new checks run from disposable test disks. Production player, mixer
and scheduling policy stay unchanged. No benchmarks, sample clips or
new CTests enter the normal build or CI. The HDA interruption hook is
compiled only with `SYLLABLE_HDA_RESUME_TEST=ON`.

## 3R.1 — five minutes with three clients

MediaPlayer plays the 320×180, 30 fps H.264/AAC fixture. Two independent
shared PCM connections start once its audio and video are moving.
Each sends five minutes of stereo silence in 512-frame writes. Each
stream must drain the exact negotiated number of frames. A gap on
several streams can describe one device event. Check the per-stream
counters even when the final sample counts match.

The test samples the audio clock minus the visible picture timestamp
every 50 ms. Drift is the change in mean frame age between seconds
3–8 and 294–299. This includes normal frame hold. It cannot measure
sound arrival at the speaker or panel latency. Growth compares guest
free pages at the end of those windows. The second run also subtracts
the change in block cache. The residual covers the whole guest, so
these two observations alone cannot establish a leak.

The first run overlapped other functional tests. It reported no
player underruns. The two QEMU SSE2 companions each reported one
starvation. Early-to-late mean frame age changed by −0.9 to +0.6 ms
over the six runs. Guest memory use grew by 13,620 to 13,848 KiB.
The repeat below separates block cache growth. Gaps are per stream
in player, companion 0, companion 1 order. All memory figures are KiB.

| Repeat | Shown / 9000 | CPU % | Age early, late ms | Drift ms | Worst ms | Gaps | Growth | Cache | Other |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 9000 | 2.2 | 17.3, 17.5 | 0.2 | 35.0 | 0/0/0 | 13748 | 13568 | 180 |
| Hyper-V SSE2 | 9000 | 2.1 | 17.7, 18.1 | 0.3 | 35.1 | 0/0/0 | 13628 | 13440 | 188 |
| VirtualBox i686 | 9000 | 11.3 | 19.1, 18.6 | -0.4 | 37.1 | 0/0/0 | 13624 | 13440 | 184 |
| VirtualBox SSE2 | 9000 | 12.3 | 18.4, 18.9 | 0.5 | 37.1 | 0/0/0 | 13616 | 13440 | 176 |
| QEMU i686 | 9000 | 39.8 | 19.6, 19.5 | -0.2 | 42.7 | 0/0/0 | 13720 | 13440 | 280 |
| QEMU SSE2 | 9000 | 39.7 | 18.7, 17.9 | -0.8 | 36.4 | 0/0/0 | 13720 | 13440 | 280 |

## 3R.2 — real desktop changes

The test switches away through appserver while fullscreen. It waits
for the actual activation callback and the active desktop number,
checks continuing audio without additional displayed frames, returns,
waits for new video and verifies fullscreen and the original window
bounds on exit. It minimizes and restores through the desktop, then
runs a second switch with a two-entry playlist. The first entry
advances in the background. The video tail of the second finishes
after audio. A minimized clip also reaches completion.

## 3R.3 — device interruption and mixer restart

The disposable HDA build invokes the driver’s suspend and resume
callbacks outside the control and interrupt locks on the first paused
position query with queued samples and again after one second of
active DMA. Each trigger fires once per controller per boot. There
is no additional device command. The first test wakes a paused PCM
waiter, rejects the stale descriptor with EIO, reopens and drains
512 frames. The second interrupts the installed mixer during playback.
The player must reconnect once on the same device, advance audio by
another half second and display fresh video.

Both builds on QEMU and VirtualBox passed both interruptions twice.
Each kernel log recorded two successful returns. With the normal
driver both guests also passed the independent mixer termination
checks during playback and while paused with a seek. Hyper-V uses a
private timed mixer and has no supported HDA device in this setup.
These checks leave whole-system ACPI sleep, physical controllers
and end-to-end output latency open.

## 3R.4 — bounded memory pressure

On each 512 MiB guest the test populates anonymous mappings in 4 MiB
steps with a 64 MiB free-page reserve and a 384 MiB cap. It opens
720p30, alternates fullscreen and windowed mode four times and requires
two new pictures plus audio progress after each change. The sampled
working set and the loss of free memory after unmapping must each
stay under 48 MiB. The test then replaces the active movie with a
two-second clip and checks video and a finished, empty audio queue.
It does not drive the kernel to OOM or force allocation failure.

All six short checks held 384 MiB. Free and peak are KiB. Peak is
the largest sampled decrease after applying pressure. Fresh measures
the first new picture after the separate resize to a 520×300 view.
There were no reported player gaps during transitions or pressure.

| Guest | Free before | Free held | Peak | Free released | Fresh ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 481428 | 87804 | 25476 | 458788 | 61.2 |
| Hyper-V SSE2 | 480932 | 87308 | 25524 | 458244 | 61.0 |
| VirtualBox i686 | 483408 | 89808 | 27752 | 460608 | 62.5 |
| VirtualBox SSE2 | 482944 | 89332 | 28316 | 460056 | 62.8 |
| QEMU i686 | 482776 | 89156 | 25192 | 462460 | 2440.6 |
| QEMU SSE2 | 482372 | 88760 | 27328 | 460464 | 2180.7 |

## 3R.5 — conditional fixes

The first pressure check observed completion of the retiring worker
on all six guests. `Load` replaces the file asynchronously. The test
now waits for the replacement clip’s duration, displayed picture and
played samples before calling `WaitForEnd`. The player already followed
that contract.

One QEMU SSE2 short run failed the existing exact event-count check
after the deliberately starved stream restarted. Both profiles passed
on the repeat. One overlapping Hyper-V i686 release boot was refused
for lack of host RAM. Its replacement passed. Both builds completed
the 256-session release check on Hyper-V and VirtualBox. QEMU used
the 16-session check plus the independent five-minute soak.

The second soak overlapped several other VM runs including release
checks. The host ran out of spare RAM for another VM. VirtualBox i686
reported three underruns on each stream and SSE2 reported none.
QEMU i686 reported 41 on the player, with a worst frame age of
4.65 seconds. QEMU SSE2 logged an HDA command response timeout,
the mixer exited with status 1 and a companion write failed. This was
a failed test. The driver marks the controller failed after a 50 ms
command wait. The log cannot distinguish a missed response from a
delayed guest. Both HDA pairs were repeated without other VM jobs.
The table uses that repeat for HDA and the second run for Hyper-V.

All six configurations in the table completed the repeat with zero
gaps or recoveries, all 9,000 pictures and 176–280 KiB of growth
after subtracting block cache. Each stream drained 13,230,000
frames on VirtualBox and 14,400,000 on the other two guests.
The private Hyper-V sink deliberately consumes audio 2% fast,
so 300 seconds of media took 294.3 seconds including startup.
Frame age remained stable against this faster clock.

The manual runners flag HDA response timeouts and warn about nonzero
soak underruns or reconnects separately from exact audio delivery.
There is insufficient evidence to change the production timeout,
audio queue size, or scheduling policy. Keep the observations in
[open item 203](open-items.md) for controlled follow-up.

## 3R.6 — before and after

Release builds compare `115caf421` with `aee170835` using the normal
driver. Both profiles ran together, one hypervisor at a time, two
vCPUs and 512 MiB per guest. Each case uses the same ten-second
fixtures as [3Q](playback-mixer-cpu.md). HDA uses QEMU WAV or
VirtualBox null output. Hyper-V uses the timed sink. First and total
are milliseconds. Slow intervals exceed 1.5 picture periods. Early
covers the first second. QEMU TCG displays too few HD pictures for
meaningful steady-state percentiles.

Across 48 video cases the player delivered the expected audio
sample counts with zero reported gaps. In 252 shared mixer trials
the only interruption was one empty stop in a baseline Hyper-V
i686 128-frame trial. All 36 direct trials reported zero gaps.
CPU averages weight the eight clips per hypervisor equally.
Window is 720p60. The other cases are fullscreen.

| Guest | Frames of 4,200 | Guest CPU % | Slow intervals |
| --- | ---: | ---: | ---: |
| Hyper-V | 4,200 → 4,200 | 19.36 → 18.80 | 0 → 0 |
| VirtualBox | 4,141 → 4,128 | 31.23 → 31.25 | 15 → 25 |
| QEMU TCG | 20 → 11 | 86.98 → 87.13 | 10 → 1 |

The short trials vary. VirtualBox i686 1080p60 recorded five slow
steady intervals after and one before, with p99 rising from 23.01
to 24.93 ms. Some individual mixer CPU medians moved by more than
5%, including VirtualBox i686 at 16 clients (16.68% → 18.26%) and
SSE2 at two clients (4.49% → 4.97%). QEMU SSE2 at one client moved
from 3.63% to 3.93%. These measurements warrant monitoring. Fewer
slow intervals in QEMU reflect how few frames it could display.

The kernel, appserver, MediaPlayer, audiod, libaudio, libplayback,
libvideoview, pacecheck and mixcheck matched byte for byte between
the two disks for each profile. The normal HDA module disassembly
differed only in three diagnostic line numbers, each shifted by 29.
There is no change to the playback or refill algorithm to explain
a speedup or slowdown. The comparisons measure run-to-run variation
on this host. Claiming a performance improvement would require
further evidence.

All 16 focused i686 and 13 SSE2 CTests passed, covering image and
hardware checks, CPU state and instructions, signals, poll, remapping,
memory, swap and bitmap access. All 22 release size checks passed
the 5% budget gate. The largest increase against the recorded size
budgets was 2.675% for the i686 appserver.

| Guest | Case | Shown | CPU % | First ms | Total ms | Slow early | Slow later | Steady p99 ms | Gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | Window | 600 → 600 | 14.11 → 14.31 | 81.0 → 66.0 | 9895.2 → 9881.0 | 0 → 0 | 0 → 0 | 17.11 → 17.08 | 0 → 0 |
| Hyper-V i686 | 720p60 | 600 → 600 | 17.82 → 15.77 | 29.0 → 28.3 | 9844.2 → 9843.3 | 0 → 0 | 0 → 0 | 17.98 → 17.62 | 0 → 0 |
| Hyper-V i686 | 1080p30 | 300 → 300 | 17.53 → 17.07 | 47.0 → 47.0 | 9861.3 → 9862.0 | 0 → 0 | 0 → 0 | 33.75 → 33.70 | 0 → 0 |
| Hyper-V i686 | 1080p60 | 600 → 600 | 32.61 → 32.45 | 52.2 → 54.0 | 9866.4 → 9870.0 | 0 → 0 | 0 → 0 | 17.64 → 17.63 | 0 → 0 |
| Hyper-V SSE2 | Window | 600 → 600 | 11.74 → 12.20 | 81.0 → 75.0 | 9896.2 → 9889.8 | 0 → 0 | 0 → 0 | 17.03 → 17.12 | 0 → 0 |
| Hyper-V SSE2 | 720p60 | 600 → 600 | 15.85 → 14.28 | 28.0 → 27.0 | 9842.8 → 9841.8 | 0 → 0 | 0 → 0 | 17.80 → 17.41 | 0 → 0 |
| Hyper-V SSE2 | 1080p30 | 300 → 300 | 16.07 → 15.65 | 47.0 → 45.0 | 9861.8 → 9858.8 | 0 → 0 | 0 → 0 | 33.72 → 33.70 | 0 → 0 |
| Hyper-V SSE2 | 1080p60 | 600 → 600 | 29.16 → 28.69 | 49.0 → 47.0 | 9863.8 → 9862.0 | 0 → 0 | 0 → 0 | 17.70 → 17.66 | 0 → 0 |
| VirtualBox i686 | Window | 599 → 589 | 28.80 → 29.78 | 904.6 → 925.5 | 11004.5 → 11017.1 | 3 → 3 | 0 → 0 | 19.86 → 19.89 | 0 → 0 |
| VirtualBox i686 | 720p60 | 600 → 597 | 28.85 → 28.52 | 350.6 → 413.5 | 10443.6 → 10513.1 | 1 → 1 | 0 → 0 | 19.91 → 19.97 | 0 → 0 |
| VirtualBox i686 | 1080p30 | 291 → 295 | 31.55 → 31.81 | 525.9 → 651.4 | 10651.7 → 10769.1 | 2 → 3 | 0 → 0 | 38.89 → 39.70 | 0 → 0 |
| VirtualBox i686 | 1080p60 | 580 → 581 | 39.36 → 41.10 | 524.0 → 526.1 | 10632.8 → 10617.7 | 2 → 2 | 1 → 5 | 23.01 → 24.93 | 0 → 0 |
| VirtualBox SSE2 | Window | 600 → 597 | 26.71 → 26.58 | 1008.3 → 897.5 | 11105.0 → 10992.1 | 0 → 2 | 0 → 0 | 19.11 → 19.06 | 0 → 0 |
| VirtualBox SSE2 | 720p60 | 598 → 596 | 26.87 → 26.86 | 357.7 → 354.6 | 10454.4 → 10448.1 | 1 → 2 | 0 → 0 | 19.95 → 19.75 | 0 → 0 |
| VirtualBox SSE2 | 1080p30 | 292 → 292 | 30.48 → 29.68 | 550.8 → 530.7 | 10665.4 → 10650.2 | 2 → 2 | 0 → 0 | 39.00 → 39.02 | 0 → 0 |
| VirtualBox SSE2 | 1080p60 | 581 → 581 | 37.23 → 35.70 | 520.9 → 502.5 | 10629.7 → 10603.4 | 2 → 3 | 1 → 2 | 21.89 → 22.52 | 0 → 0 |
| QEMU i686 | Window | 6 → 2 | 88.01 → 88.50 | 662.9 → 659.2 | 10692.6 → 10743.5 | 1 → 0 | 3 → 0 | — | 0 → 0 |
| QEMU i686 | 720p60 | 2 → 2 | 89.23 → 88.75 | 288.0 → 287.0 | 10304.8 → 10304.2 | 1 → 1 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p30 | 1 → 1 | 82.54 → 84.13 | 413.5 → 415.0 | 10523.2 → 10515.5 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p60 | 1 → 1 | 87.47 → 86.59 | 461.6 → 472.0 | 10535.2 → 10567.5 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | Window | 7 → 2 | 88.21 → 89.23 | 613.3 → 635.2 | 10640.6 → 10707.6 | 2 → 0 | 3 → 0 | — | 0 → 0 |
| QEMU SSE2 | 720p60 | 1 → 1 | 89.03 → 88.93 | 281.8 → 289.3 | 10304.8 → 10319.0 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p30 | 1 → 1 | 82.61 → 84.42 | 413.0 → 420.5 | 10608.7 → 10553.5 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p60 | 1 → 1 | 88.73 → 86.49 | 496.9 → 501.0 | 10560.4 → 10551.4 | 0 → 0 | 0 → 0 | — | 0 → 0 |

### Mixer CPU %

Medians of three one-second trials. First five columns use 512-frame
periods at the indicated client count. Last two use one client with
shorter periods. Gaps sum all 21 shared-stream trials per profile.

| Guest | 1 | 2 | 4 | 8 | 16 | 256 | 128 | Gaps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 0.50 → 0.35 | 0.57 → 0.47 | 0.67 → 0.61 | 0.95 → 0.88 | 1.65 → 1.59 | 0.47 → 0.45 | 0.67 → 0.67 | 1 → 0 |
| Hyper-V SSE2 | 0.43 → 0.37 | 0.71 → 0.49 | 0.78 → 0.62 | 0.98 → 0.89 | 1.63 → 1.61 | 0.47 → 0.46 | 0.70 → 0.67 | 0 → 0 |
| VirtualBox i686 | 3.20 → 3.11 | 4.87 → 4.83 | 6.91 → 7.23 | 11.60 → 12.37 | 16.68 → 18.26 | 5.34 → 5.87 | 10.07 → 10.43 | 0 → 0 |
| VirtualBox SSE2 | 3.38 → 3.08 | 4.49 → 4.97 | 7.02 → 7.61 | 11.42 → 11.73 | 16.31 → 15.46 | 5.49 → 5.79 | 11.43 → 10.37 | 0 → 0 |
| QEMU i686 | 3.33 → 3.37 | 4.85 → 5.19 | 7.40 → 7.73 | 11.90 → 12.42 | 20.13 → 20.81 | 5.83 → 6.09 | 10.75 → 11.37 | 0 → 0 |
| QEMU SSE2 | 3.63 → 3.93 | 5.43 → 5.83 | 8.40 → 8.58 | 13.75 → 14.01 | 23.26 → 23.88 | 6.73 → 6.94 | 12.69 → 12.60 | 0 → 0 |

## Running the checks manually

Prepare the [3J sample set](playback-pacing.md) including
`tools/playback-stress-samples.sh` for `h-hd.mp4` and `h-long.mp4`.
Use Release build directories already configured for each CPU profile.
Use disposable guests with no other audio clients. The recovery test
terminates the guest’s mixer.

```sh
# Normal QEMU checks and separate release soak
sh tools/benchmark-video.sh "$build" "$samples" pacing
sh tools/benchmark-video.sh "$build" "$samples" soak

# Ordinary disposable disk for Windows runners
PACING_MODE=1920x1080 sh tools/benchmark-video.sh "$build" "$samples" pacing-vhd

# Dedicated HDA test build only, one fresh boot per run
cmake -S system/sys/kernel -B "$pm_build" -DSYLLABLE_HDA_RESUME_TEST=ON
sh tools/benchmark-video.sh "$pm_build" "$samples" resume
PACING_MODE=1920x1080 sh tools/benchmark-video.sh "$pm_build" "$samples" pacing-vhd
```

Use `tools/benchmark-video.ps1` with `-Disk`, a fresh `-Out` directory
and `-Mode short`, `release`, `soak` or `bench`. Supply
`-VirtualBoxRunner` for the HDA guest. Use `-Mode resume` only
on the HDA test disk. Keep that disk out of performance comparisons.
If reusing a build directory switch the option OFF and rebuild the
disk before any other run.

On a booted disk start appserver, then run
`sh /boot/playback-checks.sh device MODE` or substitute `timed` on
Hyper-V. Use `bench` by itself for a performance run, `short` for
16 resampling sessions, `release` for 256, and `soak` separately
for five minutes of three-client playback. Keep serial and kernel
logs. A shutdown alone is insufficient to establish a pass.
