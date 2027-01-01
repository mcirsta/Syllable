# Stage 3K — playback reliability

The production change is in how VideoView gets its two shared rasters.
Keep the 512-frame mixer period, the existing audio clock and synchronized
reuse. The manual tools below distinguish a failed run from a successful
shutdown. They also separate a slow first write from later decode delays.

## 3K.1 — floating-point error

The [VirtualBox SIGFPE](playback-pacing.md#virtualbox-floating-point-exception)
remains unexplained. A waiting x87 instruction can report an earlier
exception. On a user #MF the kernel snapshots the current thread through
the existing context-save routine and reports control, status, saved
instruction pointer and unmasked pending bits before the register dump.
The normal signal path still handles the fault. No new floating-point
arithmetic or periodic work runs in the kernel.

In an isolated guest, run `/boot/cpu_state --trap` separately from ordinary
checks. It unmasks divide by zero, triggers it and exits from SIGFPE only
after checking the saved control and status in the signal frame. Expect
exit 0 and a kernel fault report. Hyper-V and VirtualBox on both profiles
reported CW 037b, SW b884 and pending 04. QEMU i686 did too, including
with MMX and FXSR disabled. Its FXSR run reported FIP zero. Preserve
both serial ports, the loaded module addresses and matching unstripped
libraries if there is another unexpected fault. There is no evidence
yet to justify masking exceptions or changing the FFmpeg resampler.

The CPU-state check now also verifies x87 exception masks. The manual
resampling test has two independent AAC sessions repeatedly convert
48 kHz stereo to 44.1 kHz while a third worker decodes H.264. Require
88,200 frames and an empty queue on every close. This exercises the
conversion even on a machine without a 44.1 kHz device.

## 3K.2 — audio deadlines

Only the private diagnostic mixer reports refill timing at stream close.
Queue depths and advances are in frames. Look at the minimum queue before
a running write, writes below one period, maximum timeout overshoot,
largest time between observed pushes and position samples, advances
over one period and device stops. `ready_at_gap` counts observations of
new underruns with at least one full contribution available to the mixer.
`last_queue` and `last_gap_us` give the preceding depth and time between
position samples for the last such underrun observation. Socket data still
waiting to be read is outside this count. These samples cannot determine
exactly when a device consumed its last frame.

For a separate instrumented build set `-DSYLLABLE_HDA_TIMINGS=ON`.
Turn it off again before benchmarking. The driver reports on clear,
outside the stream lock. It counts interrupts with no progress and
advances of two or more fragments, the longest interval between serviced
interrupts, the largest advance and position samples at least a fragment
ahead of the retired cursor. The last count can include repeated samples.
There is no logging in the interrupt handler.

VirtualBox sometimes advanced 1,024 frames at once, even in a clip with
zero gaps. QEMU's SSE2 diagnostic run saw no double advances across
the four clips. A producer can also pause longer than the device reserve.
For example a 53.8 ms interval between observed pushes and 15.9 ms
between position samples were the maxima for the same gap-free VirtualBox
clip. Maxima need not coincide. The evidence does not establish a safe
trigger for increasing the buffer. A deeper queue would affect control
latency for every app sharing that device.

A final instrumented VirtualBox SSE2 run alongside QEMU caught both
cases. One gap had a full contribution available. Between observations
59.6 ms elapsed with only 1,536 frames (34.8 ms) left. One extra
512-frame period would still have been insufficient. In another gap
the mixer had no full contribution available and 12.6 ms elapsed with
512 frames left. Device timing alone cannot explain both cases.

## 3K.3 — frame delivery

The separate pacetrace executable links the same PIC codec archives and
wraps reads during packet demux. It reports per-decoder wall time spent
in demux (including reads), reads, packet submission and frame receipt.
Queue waits are outside the codec timers. A packet under the non-reference
discard policy need not result in a skipped picture. Count actual pictures
presented against source frames, including pictures the decoder skipped.

Timing fields give count / total ms / maximum ms @ end of maximum
relative to open in ms. The view tracks waits for decoded frames, all
conversions including discarded frames, deadline misses before conversion
and at paint, wake lateness and audio clock prediction errors in both
directions. Audio start records the resume request. Second records the
duration of the second actual conversion, or −1 ms if absent. Results are printed after closing the
view. Trace runs check the decoder, conversion and drop counters. The
ordinary pacecheck remains the benchmark.

## 3K.4 — measured change

The second shared RGB32 bitmap was first written after audio started.
At 1920×1080 each bitmap covers 2,025 pages. A first write to each page
could require handling a fault and invalidating translations. VideoView
now hints that it will overwrite the entire shared raster. For requests
up to 8 MiB the server uses the existing full allocation path with cleared
pages and a single translation flush at allocation. Larger requests and
ordinary bitmaps keep demand allocation. The cap applies per raster.
The same owner and grant checks apply. No extra picture or copy is needed.
This commits the memory earlier and can surface allocation failure sooner.

In the first instrumented VirtualBox 1080p30 pass the longest conversion
was 874 ms on i686 and 793 ms on SSE2. An experiment waiting for picture
two before starting audio spent 574 and 480 ms converting that picture
and requested audio at 2,336 and 2,224 ms. Discard that experiment.
With eager allocation the **longest** conversions in the entire clip
were 12.9 and 10.0 ms, with audio at 878 and 1,121 ms. On a second
pass the maxima were 14.9 and 17.9 ms. Use these maxima because the
initial probe could report zero when frame two was dropped. The decoder still stalled.
For example, on the second SSE2 pass packet submission reached 350 ms
while the longest measured read was 2 ms and the longest conversion
18 ms. Investigate those stalls separately.

The corrected probe counts conversions directly. With concurrent
QEMU load, VirtualBox 1080p30 measured second conversions of 12.6 ms
on i686 and 27.0 ms on SSE2. Maximum waits for a decoded frame were
597 and 601 ms respectively. These are separate diagnostic runs.

## 3K.5 — manual validation and measurements

Reference `602a2b928` and Stage 3K, 2027-01-01. Same short H.264 and
stereo AAC fixtures, two CPUs and 512 MiB per guest, i686 and SSE2 run
together. Hyper-V used the 48 kHz timed sink at 102% speed. VirtualBox
used VBoxVGA at 1920×1080 with 44.1 kHz HDA and the host null backend.
QEMU used TCG, standard VGA and 48 kHz HDA writing WAV. These runs
cannot verify audible output, scanout or physical speaker latency.

All cases played exactly ten seconds of samples with zero decoder and
output errors. A gap can still have occurred. Each pair is before → after.
CPU is a percentage of both guest CPUs. First is time to first picture.
Slow counts intervals over 1.5 frame times. The 720p60 window was 640×360.
The full 720p60 case was scaled to 1080p on VirtualBox. Both 1080p cases
were native. There were 600 input pictures at 60 fps and 300 at 30 fps.

| Guest | Case | Shown | CPU % | First ms | Slow | Gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | Window | 600 → 600 | 14.19 → 13.53 | 89.0 → 77.0 | 0 → 0 | 0 → 0 |
| Hyper-V i686 | 720p60 | 600 → 600 | 15.74 → 14.69 | 54.0 → 41.0 | 0 → 0 | 0 → 0 |
| Hyper-V i686 | 1080p30 | 300 → 300 | 17.69 → 16.79 | 77.0 → 69.0 | 0 → 0 | 0 → 0 |
| Hyper-V i686 | 1080p60 | 599 → 600 | 32.32 → 30.59 | 101.4 → 79.0 | 1 → 0 | 0 → 0 |
| Hyper-V SSE2 | Window | 600 → 600 | 11.88 → 11.26 | 88.0 → 81.0 | 0 → 0 | 0 → 0 |
| Hyper-V SSE2 | 720p60 | 600 → 600 | 14.25 → 13.05 | 62.0 → 34.3 | 0 → 0 | 0 → 0 |
| Hyper-V SSE2 | 1080p30 | 300 → 300 | 16.28 → 15.28 | 75.0 → 68.0 | 0 → 0 | 0 → 0 |
| Hyper-V SSE2 | 1080p60 | 599 → 600 | 28.80 → 27.22 | 107.6 → 72.0 | 1 → 0 | 0 → 0 |
| VirtualBox i686 | Window | 585 → 594 | 33.80 → 30.66 | 1354.8 → 1373.0 | 3 → 2 | 1 → 0 |
| VirtualBox i686 | 720p60 | 569 → 582 | 32.69 → 30.43 | 862.8 → 635.6 | 6 → 4 | 0 → 1 |
| VirtualBox i686 | 1080p30 | 258 → 276 | 42.12 → 38.40 | 1605.7 → 1091.0 | 7 → 8 | 2 → 1 |
| VirtualBox i686 | 1080p60 | 533 → 557 | 49.85 → 45.28 | 1556.9 → 888.6 | 4 → 11 | 3 → 0 |
| VirtualBox SSE2 | Window | 577 → 588 | 31.20 → 30.97 | 1335.0 → 1447.4 | 5 → 6 | 1 → 0 |
| VirtualBox SSE2 | 720p60 | 573 → 590 | 32.44 → 30.46 | 872.7 → 688.5 | 3 → 6 | 1 → 1 |
| VirtualBox SSE2 | 1080p30 | 260 → 273 | 41.80 → 37.30 | 1602.3 → 1333.0 | 2 → 5 | 3 → 1 |
| VirtualBox SSE2 | 1080p60 | 599 → 536 | 45.04 → 43.01 | 1858.0 → 1033.9 | 2 → 8 | 1 → 0 |
| QEMU i686 | Window | 1 → 3 | 89.12 → 87.65 | 742.2 → 776.9 | 0 → 1 | 0 → 0 |
| QEMU i686 | 720p60 | 1 → 1 | 89.67 → 89.91 | 425.4 → 340.8 | 0 → 0 | 0 → 0 |
| QEMU i686 | 1080p30 | 1 → 1 | 82.40 → 82.10 | 792.3 → 530.3 | 0 → 0 | 0 → 0 |
| QEMU i686 | 1080p60 | 1 → 1 | 85.84 → 84.22 | 819.9 → 631.5 | 0 → 0 | 0 → 0 |
| QEMU SSE2 | Window | 1 → 5 | 88.95 → 89.31 | 747.9 → 699.7 | 0 → 2 | 0 → 0 |
| QEMU SSE2 | 720p60 | 1 → 1 | 89.03 → 89.83 | 461.9 → 330.0 | 0 → 0 | 0 → 0 |
| QEMU SSE2 | 1080p30 | 1 → 1 | 82.55 → 84.20 | 681.3 → 521.4 | 0 → 0 | 0 → 0 |
| QEMU SSE2 | 1080p60 | 1 → 1 | 84.08 → 84.25 | 770.9 → 640.2 | 0 → 0 | 0 → 0 |

QEMU did too little video work for useful frame percentiles. Use it as
an overload and audio-progress test. In the separate instrumented pass
under concurrent host load QEMU i686 reported one 1080p60 underrun.
The previous observation had 438 frames available (9.1 ms) and the next
came 10.3 ms later. A VirtualBox SSE2 diagnostic underrun similarly had
512 frames (11.6 ms) then 12.1 ms between observations. Neither had
a full contribution ready when the mixer observed the gap.

### Mixer CPU %

Medians of three one-second trials. First five columns use 512-frame
periods at the indicated client count. Last two use one client with
shorter periods. Zero shared-stream gaps across the 21 trials per row
on each side. The production mixer scheduling and buffering are unchanged.
Small differences here include run-to-run variation.

| Guest | 1 | 2 | 4 | 8 | 16 | 256 | 128 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 0.36 → 0.36 | 0.45 → 0.47 | 0.62 → 0.62 | 0.92 → 0.91 | 1.60 → 1.56 | 0.47 → 0.46 | 0.68 → 0.66 |
| Hyper-V SSE2 | 0.35 → 0.37 | 0.48 → 0.48 | 0.63 → 0.64 | 0.93 → 0.94 | 1.68 → 1.60 | 0.47 → 0.48 | 0.72 → 0.69 |
| VirtualBox i686 | 3.50 → 3.21 | 5.73 → 5.55 | 9.26 → 7.45 | 13.27 → 11.26 | 19.11 → 16.28 | 6.72 → 5.69 | 12.94 → 11.98 |
| VirtualBox SSE2 | 3.42 → 3.54 | 5.36 → 5.21 | 8.40 → 8.44 | 12.24 → 12.20 | 19.44 → 18.94 | 6.20 → 6.59 | 13.72 → 12.55 |
| QEMU i686 | 3.20 → 3.20 | 5.05 → 5.07 | 7.81 → 7.68 | 12.64 → 12.35 | 21.03 → 19.93 | 5.51 → 5.39 | 10.56 → 9.84 |
| QEMU SSE2 | 3.69 → 3.69 | 5.72 → 5.64 | 8.48 → 8.74 | 14.09 → 14.07 | 23.56 → 23.43 | 6.34 → 6.15 | 11.90 → 11.35 |

### VirtualBox repeat in the same boot

The initial SSE2 1080p60 run lost 63 pictures. To isolate the hint,
compile two copies of the normal pacing program, one with the hint
removed. Run only the two native 1080p cases in each, in order A B B A A B
with A requesting ordinary shared bitmaps. Keep the kernel, server,
mixer and files fixed. Both profiles ran side by side. These are medians
of three runs per path. Gaps are totals. The interval columns give the
median of the three per-run percentiles, in ms.

| Profile and input | Shown | CPU % | First ms | Slow | Interval p95 | Interval p99 | Gaps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| i686 30 | 269 → 272 | 43.44 → 37.61 | 1746 → 1226 | 4 → 4 | 38.86 → 39.85 | 121.36 → 149.42 | 1 → 0 |
| i686 60 | 510 → 549 | 50.58 → 47.94 | 1557 → 1161 | 7 → 8 | 21.81 → 21.09 | 25.91 → 28.09 | 3 → 0 |
| SSE2 30 | 262 → 281 | 42.01 → 37.96 | 1940 → 1424 | 3 → 6 | 39.84 → 38.89 | 66.77 → 159.39 | 0 → 1 |
| SSE2 60 | 507 → 536 | 48.51 → 47.39 | 1616 → 1104 | 3 → 6 | 21.91 → 21.10 | 24.82 → 25.86 | 1 → 0 |

The 60 fps loss did not repeat. The tradeoff is visible at 30 fps.
The SSE2 p99 interval also went from 41.9 to 233.0 ms in the initial
comparison. A few very long stalls can lose many frames while counting
as only a few slow intervals. Keep the hint for the repeatable first
picture and CPU benefits and the higher median frame count. Track the
worse tail intervals and the remaining device gaps under item 203.
Neither the main 12 → 4 gap count nor the repeat 5 → 1 proves glitch-free
playback.

### Checks and cost

Both profiles passed the short QEMU suite and release-length resampling
on Hyper-V and VirtualBox with the short video set. Device recovery was
exercised on QEMU and VirtualBox. The original SIGFPE did not recur.
The functional subset passed 11 tests on i686 and eight on SSE2, covering
bitmap access, CPU state, instruction checks, hardware and the image.
The i686 checks include x87-only, Pentium II and Pentium III models.

Kernel size grew by 192 bytes to 690,036. Installed root sizes stayed at
31,347,601 and 33,075,421 bytes and ISOs at 32,579,584 and 34,308,096
bytes for i686 and SSE2 respectively. The deterministic budgets passed.
At 1080p each of the two existing RGB32 rasters takes 8,294,400 bytes.
The initial VirtualBox native runs differed by at most 420 KiB in sampled
peak system memory per case. That includes other guest activity. No new
production dependency, service, polling or buffer was added.

### How to reproduce

Generate the [3J sample set](playback-pacing.md) with the short preset
in a fresh directory. On each profile run the following manually.

```sh
sh tools/benchmark-video.sh "$build" "$samples" pacing
sh tools/benchmark-video.sh "$build" "$samples" pacing-vhd
PACING_MODE=1920x1080 sh tools/benchmark-video.sh "$build" "$samples" pacing-vhd
```

The first command runs QEMU with HDA, three mixer sweeps and the four
ordinary pacing cases, then the short diagnostic suite. Use the first
VHD for Hyper-V. Use the fixed-mode VHD with the VirtualBox custom modes
described in the 3J notes. Run from a Windows copy of tools with the
Hyper-V helper beside the new wrapper. Use separate output directories.

```powershell
.\benchmark-video.ps1 -Disk $hvDisk -Out .\hv-run -Mode bench
.\benchmark-video.ps1 -Disk $vbDisk -Out .\vb-run -Mode release -VirtualBoxRunner $runner
.\benchmark-video.ps1 -Out .\vb-run -Mode release -Device -VerifyOnly
```

The VirtualBox adapter is external to this repository. It must create a
disposable guest with HDA enabled, accept ProfileDisk, Out, Cpus, Say and
Wait and save serial1.txt and serial2.txt. With another VM launcher, start
appserver, wait for it to be ready and use the following on the guest shell.
Use `timed` instead of `device` for the private Hyper-V mixer. Choose
`bench`, `short` or `release`. Save both serial ports for verification.

```sh
sh /boot/playback-checks.sh device short; echo playback_rc=$?
```

Short runs check CPU state, 16 resampling sessions, stream events, player
transitions, mixer recovery on HDA and four traced clips. Release raises
the resampling count to 256. Clip duration is set when generating samples,
independently of that count. Only run recovery on a disposable system.
It deliberately terminates the active mixer. Keep the intentional x87
trap in a different boot from the checks that reject faults.

The wrapper checks the shell status, clip identities, stage markers and
kernel log. It ignores terminal color sequences. Replaying the historical
failed VirtualBox log now fails verification despite a clean shutdown.
The manual programs, timing probes and fixtures stay out of the system
image and normal CI. The existing CPU and bitmap functional tests still
run normally. Complete the image build before starting CTest.
