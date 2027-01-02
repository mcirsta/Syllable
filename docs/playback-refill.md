# Stage 3P — HDA refill notifications and first frames

**Follow-up.** HDA interrupts improved refill timing in VirtualBox.
The [matched mixer checks](#matched-mixer-checks) also showed a repeatable
CPU cost. [Stage 3Q](playback-mixer-cpu.md) measured the work per refill
and removed redundant position reads. The conditional changes to
buffering and startup were omitted.

## 3P.1 — first-picture measurements

The manual playback trace records elapsed microseconds from just before
VideoView::Open through the first completed window sync. It separates
worker launch, opening the video decoder and audio session, first
decode, frame preparation, bitmap allocation through the window thread,
conversion, posting, dispatch, drawing and server sync. Each field is a
wall-time interval. Decoder workers and audio setup can overlap. The
time in a phase includes waits, so these numbers cannot be interpreted
as CPU time per function.

The ordinary pace benchmark still plays the entire clip and reports
first_ms from the view. Its clock starts just before worker creation.
The new PACE_STARTS mode opens 1080p60 repeatedly on the same view,
waits for the first synced picture with a bounded semaphore wait, then
closes and joins the session. It does not preroll or play the full clip.
The diagnostic mixer acknowledges a flushed report via a pipe after
the stream closes. This prevents its console lines from splitting the
player's report. No trace pipe is created by the installed service.

## 3P.2 — device observations

The optional HDA timing build retains the first eight underruns per
stream. It logs the last position sample, queued frames at that sample,
IRQ interval, final advance and guest timestamp on clear. The matching
private mixer trace records the preceding wait, position delta, elapsed
time and availability of client PCM. Both keep counting beyond eight.
The maximum lead is the largest positive difference between sample
progress at nominal rate and elapsed guest time over one observation
interval. A jump can include batched position updates and timekeeping
granularity. It does not by itself prove a faster hardware clock.

## 3P.3 — interrupt-driven refill

A poll on the exclusive HDA writer becomes writable when at most two
periods remain on the device, or when an error or reset requires another
position check. Registration, interrupt retirement and removal use the
same stream lock. Paused playback waits for resume or reset. A wakeup
detaches each request before signalling it, including duplicate entries.
The read-only discovery handle has no playback readiness.

The mixer adds the borrowed descriptor to its existing ppoll alongside
clients only for a running stream waiting for the two-period refill
point. A position check still decides whether to write. An unsupported
backend, a timed sink or a late peer needing the one-period reserve
continues on the existing deadline. An early writable result with the
queue still above target disables the descriptor for that opening.
The original finite timeout remains in place for missed interrupts.
There is no new thread, idle timer or increase in queue depth.

### First VirtualBox comparison

A diagnostic prototype alternated timer, interrupt, interrupt, timer
in a single boot per profile. Each invocation played ten seconds each
of 1080p30 and 1080p60 on a private 44.1 kHz mixer. Conditions on the
host varied. Each mode had 1,800 possible pictures per profile.

| Profile | Position jumps over one period | Device gaps | Shown |
| --- | ---: | ---: | ---: |
| i686 | 222 → 6 | 1 → 0 | 1,722 → 1,753 |
| SSE2 | 186 → 6 | 1 → 0 | 1,757 → 1,759 |

The i686 gap occurred across 17.57 ms with 1,024 frames previously
queued and no intervening blocking wait. The SSE2 gap followed a wait
21.39 ms late with 1,536 frames previously queued. Both had PCM ready.
The matching kernel records put the empty-queue IRQ 15.14 and
29.06 ms after the last position samples. The observed reserves at
44.1 kHz would normally last 23.22 and 34.83 ms. The final IRQ
intervals were 12.17 and 3.01 ms. This is why a wall-clock deadline
can miss a refill even when PCM is available.

This was enough evidence to try the interrupt path in the installed
mixer. The return to timer-only operation remains available for manual
comparison in the private mixer.

### Reverse-order comparison

The integrated version repeated the test with interrupts first and
last. Each two-clip run opened a new private mixer, with its normal
nice value, 512-frame output periods and the production readiness
path. Two profiles of QEMU and VirtualBox exercised the host together
for this stress test. These are separate from the release benchmarks.
Columns read timer → interrupt regardless of order.

| Guest | Jumps | Gaps | Shown | Average CPU % | Readiness returns | Timeout returns |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| VirtualBox i686 | 145 → 5 | 1 → 0 | 1,763 → 1,744 | 40.08 → 40.52 | 3,420 | 10 |
| VirtualBox SSE2 | 151 → 4 | 0 → 0 | 1,740 → 1,769 | 37.61 → 37.54 | 3,418 | 15 |
| QEMU i686 | 193 → 171 | 0 → 0 | 4 → 4 | 86.69 → 86.67 | 3,454 | 1,362 |
| QEMU SSE2 | 164 → 181 | 0 → 0 | 4 → 4 | 86.92 → 87.22 | 3,404 | 1,405 |

The last two columns count waits with the HDA descriptor armed.
Client socket events can also end a wait. Readiness includes immediate
registration as well as wakes from interrupts. The timer-only i686
VirtualBox gap followed an 11.61 ms request that returned 26.64 ms late.
QEMU used the timeout fallback frequently and showed no consistent
improvement in position jumps. The short suites separately checked
Hyper-V with no device descriptor.

## 3P.4 — reserve decision

VirtualBox position jumps greater than a period fell from 704 to 21
across the two comparisons. A jump counts a large position change
between samples. The device reports an underrun separately when it
runs out of data. Device gaps went from three to zero across the same
sixteen clips per mode. That supports the interrupt path. There was no residual
pattern here to justify raising latency with adaptive buffering. Keep
the three-period prime, two-period refill and one-period reserve when
waiting on a late peer. No additional queue, polling loop, priority
change or scheduler change was needed.

## 3P.5 — Hyper-V SSE2 startup

The 3O 1080p60 observations were 45 → 75 and 49 → 65 ms. A fresh
3O baseline this time started in 47 ms. To isolate the kernel, four
fresh two-vCPU Hyper-V boots used the same SSE2 image, player probe,
timed mixer and clip. Only the kernel changed. Each boot opened the
same clip ten times. These ran one at a time, independently of our
other guest tests. The host was shared.

| Kernel | Boot | First open ms | Following nine median ms |
| --- | ---: | ---: | ---: |
| 3N | 1 | 130.1 | 63.0 |
| 3O | 2 | 91.1 | 51.1 |
| 3O | 3 | 87.0 | 51.0 |
| 3N | 4 | 87.0 | 51.0 |

Medians over 18 warm opens on each kernel, in milliseconds. Phase
medians need not sum to the median total.

| Kernel | Video open | Audio setup | First decode | Bitmap | Convert | Sync | Total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 3N | 7.75 | 15.00 | 24.00 | 1.00 | 2.98 | 2.00 | 52.01 |
| 3O | 6.99 | 16.02 | 22.99 | 1.00 | 2.22 | 1.74 | 51.01 |

The delay did not follow the kernel in this comparison. The first boot
was slowest. These isolated 60 fps opens differ from switching from a
30 fps clip within a running player. Keep the existing decoder choice,
worker scheduling and first-picture behavior. A cold first open here
means the first in a guest, with no attempt to flush host caches.

## 3P.6 — release benchmarks

The 3O baseline is 3df5dc64f, compared with 819c1439f. Both use
the ordinary mixer and driver, with HDA and poll timing options off.
Each run used two vCPUs and 512 MiB per guest, both CPU profiles
together, one hypervisor at a time. Hyper-V used the timed sink, VirtualBox HDA used null host
output and QEMU TCG used emulated HDA with WAV output. Audio counts
describe delivery in the guest. Host scheduling can vary across runs.

Ten-second H.264/AAC clips start with a 640×360 window playing 720p60
and continue fullscreen. VirtualBox upscales fullscreen 720p to 1080p.
The 30 fps clips contain 300 pictures and the others 600. Slow means
over 1.5 frame periods. Early intervals start in the first second.
QEMU produced too few pictures for steady-state percentiles.

| Guest | Case | Shown | CPU % | First ms | Total ms | Slow early | Slow later | Steady p99 ms | Gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | Window | 600 → 600 | 15.39 → 15.16 | 76.0 → 84.0 | 9889.3 → 9900.8 | 0 → 0 | 0 → 0 | 18.07 → 18.02 | 0 → 0 |
| Hyper-V i686 | 720p60 | 600 → 600 | 17.36 → 17.21 | 32.0 → 30.0 | 9846.2 → 9846.9 | 0 → 0 | 0 → 0 | 19.23 → 18.99 | 0 → 0 |
| Hyper-V i686 | 1080p30 | 300 → 300 | 17.42 → 18.14 | 48.1 → 47.0 | 9863.2 → 9862.8 | 0 → 0 | 0 → 0 | 33.70 → 34.80 | 0 → 0 |
| Hyper-V i686 | 1080p60 | 600 → 600 | 34.53 → 32.65 | 51.0 → 53.0 | 9865.8 → 9867.8 | 0 → 0 | 0 → 0 | 20.02 → 17.59 | 0 → 0 |
| Hyper-V SSE2 | Window | 600 → 600 | 13.14 → 13.00 | 81.0 → 83.0 | 9895.2 → 9898.5 | 0 → 0 | 0 → 0 | 18.07 → 18.04 | 0 → 0 |
| Hyper-V SSE2 | 720p60 | 600 → 600 | 15.84 → 15.57 | 30.0 → 28.0 | 9844.2 → 9843.0 | 0 → 0 | 0 → 0 | 19.50 → 19.00 | 0 → 0 |
| Hyper-V SSE2 | 1080p30 | 300 → 300 | 15.84 → 16.48 | 47.0 → 50.0 | 9862.2 → 9866.0 | 0 → 0 | 0 → 0 | 33.69 → 34.74 | 0 → 0 |
| Hyper-V SSE2 | 1080p60 | 600 → 600 | 30.77 → 29.05 | 47.0 → 44.0 | 9861.2 → 9859.0 | 0 → 0 | 0 → 0 | 20.15 → 17.78 | 0 → 0 |
| VirtualBox i686 | Window | 589 → 596 | 33.90 → 31.42 | 982.4 → 970.6 | 11091.8 → 11074.5 | 3 → 3 | 0 → 0 | 22.88 → 19.87 | 0 → 0 |
| VirtualBox i686 | 720p60 | 592 → 589 | 30.93 → 31.60 | 399.5 → 407.2 | 10501.1 → 10508.2 | 2 → 3 | 0 → 0 | 22.20 → 21.86 | 0 → 0 |
| VirtualBox i686 | 1080p30 | 288 → 293 | 37.40 → 39.82 | 754.2 → 747.0 | 10867.8 → 10871.8 | 3 → 3 | 0 → 0 | 42.84 → 42.60 | 0 → 0 |
| VirtualBox i686 | 1080p60 | 587 → 578 | 48.27 → 45.64 | 596.8 → 575.2 | 10720.1 → 10692.3 | 3 → 3 | 7 → 4 | 25.81 → 24.90 | 0 → 0 |
| VirtualBox SSE2 | Window | 600 → 600 | 29.72 → 27.96 | 974.3 → 916.0 | 11079.2 → 11016.1 | 1 → 0 | 1 → 1 | 22.28 → 19.93 | 0 → 0 |
| VirtualBox SSE2 | 720p60 | 598 → 599 | 28.81 → 31.12 | 400.5 → 386.2 | 10484.5 → 10485.0 | 1 → 2 | 0 → 0 | 21.07 → 20.98 | 0 → 0 |
| VirtualBox SSE2 | 1080p30 | 294 → 291 | 32.76 → 31.35 | 668.6 → 588.4 | 10784.5 → 10698.0 | 3 → 2 | 0 → 0 | 40.85 → 40.72 | 0 → 0 |
| VirtualBox SSE2 | 1080p60 | 586 → 588 | 41.27 → 41.02 | 511.4 → 585.8 | 10651.9 → 10705.4 | 2 → 2 | 1 → 2 | 22.92 → 22.93 | 0 → 0 |
| QEMU i686 | Window | 2 → 2 | 90.07 → 88.98 | 790.8 → 696.1 | 10857.4 → 10726.4 | 1 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 720p60 | 1 → 1 | 90.36 → 88.97 | 356.5 → 296.0 | 10395.8 → 10314.2 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p30 | 1 → 1 | 86.75 → 83.83 | 468.4 → 409.8 | 10585.4 → 10439.5 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p60 | 1 → 1 | 90.08 → 88.62 | 565.9 → 452.9 | 10677.9 → 10489.7 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | Window | 2 → 3 | 89.86 → 88.81 | 774.6 → 652.9 | 10844.7 → 10684.3 | 1 → 1 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 720p60 | 1 → 1 | 90.59 → 88.56 | 356.3 → 271.9 | 10423.9 → 10289.5 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p30 | 1 → 1 | 86.29 → 84.41 | 475.6 → 442.0 | 10575.5 → 10522.1 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p60 | 1 → 1 | 89.17 → 87.93 | 610.2 → 492.8 | 10753.5 → 10520.3 | 0 → 0 | 0 → 0 | — | 0 → 0 |

### Mixer CPU %

Medians of three one-second trials. First five columns use 512-frame
periods at the indicated client count. Last two use one client with
shorter periods. Gaps sum all 21 shared-stream trials per profile.

| Guest | 1 | 2 | 4 | 8 | 16 | 256 | 128 | Gaps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 0.39 → 0.38 | 0.48 → 0.51 | 0.69 → 0.65 | 1.14 → 1.00 | 1.74 → 1.92 | 0.56 → 0.52 | 0.78 → 0.76 | 0 → 0 |
| Hyper-V SSE2 | 0.40 → 0.38 | 0.53 → 0.53 | 0.74 → 0.68 | 1.07 → 1.07 | 1.80 → 1.83 | 0.56 → 0.53 | 0.82 → 0.81 | 0 → 0 |
| VirtualBox i686 | 3.89 → 4.15 | 5.66 → 6.09 | 8.21 → 8.53 | 13.67 → 13.18 | 19.48 → 20.01 | 6.44 → 7.83 | 12.82 → 14.37 | 1 → 0 |
| VirtualBox SSE2 | 3.74 → 3.97 | 5.52 → 5.72 | 8.06 → 7.67 | 10.87 → 11.93 | 16.29 → 16.66 | 7.19 → 7.07 | 13.92 → 14.27 | 1 → 0 |
| QEMU i686 | 6.05 → 3.34 | 6.53 → 5.29 | 9.78 → 8.11 | 20.08 → 12.92 | 30.73 → 21.24 | 12.27 → 5.86 | 18.40 → 11.46 | 6 → 0 |
| QEMU SSE2 | 6.18 → 3.90 | 8.17 → 5.81 | 11.17 → 8.60 | 21.41 → 14.19 | 33.08 → 24.16 | 13.74 → 6.97 | 20.11 → 12.35 | 20 → 0 |

### Interpretation

All 48 playback cases delivered the expected ten seconds of audio,
with no reported gaps before or after. Mean guest CPU is the arithmetic
mean of the eight clip percentages per platform.

- Hyper-V displayed all 4,200 pictures each time. Mean CPU went from
  20.04% to 19.66%. SSE2 1080p60 startup went from 47 to 44 ms. It had no
  slow intervals. This is a timed-output control.
- VirtualBox displayed 4,134 of 4,200 pictures both times. Mean CPU went
  from 35.38% to 34.99%. The i686 1080p60 case lost nine pictures but
  had three fewer slow intervals after startup. SSE2 1080p60 started
  74.4 ms later, while SSE2 1080p30 started 80.2 ms earlier. Frame
  delivery and startup remain variable. The two gaps in the baseline
  mixer trials were both at 128 frames. The new mixer had none. Some
  one-second CPU medians increased, including i686 at 256 frames
  (+1.39 percentage points) and 128 frames (+1.55 points).
- QEMU TCG displayed 10 → 11 of 4,200 pictures. Mean CPU went from
  89.15% to 87.51%. It remains useful for functional checks under
  overload. Its 26 → 0 mixer gaps coincided with unusually high CPU
  use in the baseline. Other QEMU jobs were observed during this
  work, including near the end of the final video run. These figures
  alone cannot establish how much the interrupt path helped.

### Matched mixer checks

Repeating the 21 one-second mixer trials with both revisions of the
same profile running concurrently in QEMU gave zero device gaps on
i686 both times. On SSE2 the baseline had one at 128 frames and the
new version had zero. One-client CPU medians at 512 frames went from
3.86% to 3.80% on i686 and 4.33% to 4.30% on SSE2. None of the fourteen
matched CPU medians increased by more than 5%. The much larger difference
in the first run did not repeat.

The VirtualBox check used medians of three five-second trials with
512-frame periods. First, i686 ran the change alongside the SSE2
baseline, then the revisions were swapped. The second check paired
the two revisions of each profile, SSE2 first. CPU is active time
across the two guest CPUs and includes client and kernel work.

| VirtualBox | Clients | First check CPU % | Same profile CPU % |
| --- | ---: | ---: | ---: |
| i686 | 1 | 2.87 → 3.84 | 3.03 → 3.85 |
| i686 | 8 | 10.80 → 10.75 | 10.94 → 11.96 |
| SSE2 | 1 | 3.08 → 3.85 | 3.12 → 3.96 |
| SSE2 | 8 | 10.75 → 11.60 | 10.70 → 12.56 |

All 48 five-second trials completed without gaps. The one-client cost
repeated, as did the SSE2 eight-client increase. At eight clients on
i686 only the matched check showed an increase.
The ordinary video comparisons did not show a corresponding increase
in mean CPU. The matched trials measure whole-guest CPU. They do not
isolate the cost of wakeups, position queries or virtual device access.
Repeat on an idle host and measure wakeups and CPU per refill before
changing the threshold or adding heuristics.

The single-client regression exceeded 5% relative to the old mixer.
It prompted the [Stage 3Q comparison](playback-mixer-cpu.md#longer-virtualbox-check-against-3o)
under the [lightweight policy](lightweight-policy.md). No exception
or budget change was made.

### Tests and footprint

The focused CTest runs passed 16 tests on i686 and 13 on SSE2,
including poll, signals, memory, remapping, swap, bitmap access,
CPU state, instruction checks, hardware and images. The i686 set
included Pentium II and III models. The short playback checks passed
on all six combinations after retries. They checked indexed recovery,
fallback, resampling, background and minimized playlists, transitions,
audio events and device recovery where available. All 24 diagnostic
clips had correct sample counts and zero gaps. The separate transition
tests reported one gap on VirtualBox SSE2, two on QEMU i686 and one
on QEMU SSE2. These are still open in item 203.

On loaded QEMU i686 the resized view repainted in 27 ms but the
player dropped 106 pictures without converting another one. The
eight-second wait for a fresh picture failed. SSE2 twice timed out
earlier waiting for a second picture. Rechecks passed with the same
deadline, with a new raster after 7.41 s on i686 and 2.26 s on SSE2.
Other guest tests were active during some runs. The SSE2 recheck ran
alone. There is still little margin on i686.

An early timing build failed to load the HDA module due to a compiler
copy helper. An explicit kernel copy fixed it. Interleaved serial
reports on VirtualBox prompted the diagnostic acknowledgement.
Final direct PCM checks on both builds on QEMU and VirtualBox covered
duplicate poll entries, timeout removal, pause and resume, clear from
a second process while paused, intentional starvation, a complete
48,000-frame playback and a signal during a blocked write. Review found a
missed wakeup on clear and prompted a regression test. The final driver
clears the pause flag before waking writers. Both final Hyper-V builds
also passed ten consecutive first-picture checks.

All 22 deterministic Release size checks passed. The kernel stayed at
691,720 bytes. The HDA module grew by 96 bytes to 36,232. The i686
audiod text grew by 464 bytes, crossing an alignment boundary. Its
executable grew from 22,032 to 26,128 bytes, the existing SSE2 size.
The i686 root and ISO grew by 4,096 bytes each to 31,363,997 and
32,595,968. SSE2 stayed at 33,087,721 and 34,320,384 respectively.

### Reproduce

Follow the [manual guest procedure](playback-overload.md#reproduce)
with separate disks for 3df5dc64f and Stage 3P. Use the ordinary
bench mode for the release tables and short for functional checks.
The timing build adds `-DSYLLABLE_HDA_TIMINGS=ON` for the kernel
observations. After starting appserver in a disposable guest, compare
the two HDA modes twice each in opposite orders. Run the timed
startup check separately on Hyper-V.

```sh
PACE_HD=1 /boot/mixtrace --trace
PACE_TIMER=1 PACE_HD=1 /boot/mixtrace --trace
PACE_STARTS=10 /boot/mixtrace --trace-timed
```

On an idle single-controller HDA guest, run
`/boot/pcm /dev/audio/hda_*_pcm --signal` before using the mixer.
Use `/boot/mixcheck --steady` for repeated five-second mixer trials.
All performance probes remain outside normal CI.
