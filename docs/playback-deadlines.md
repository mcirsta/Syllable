# Stage 3O — poll deadlines and fresh frames

## 3O.1 — wait diagnostics

Configure with `-DSYLLABLE_POLL_TIMINGS=ON` for investigation. The kernel
counts finite poll and select returns at least 2 ms late and retains
the four worst per thread. It prints them at thread exit, with no logging
inside the wait, interrupt or scheduler. Slots are unordered. All times
are monotonic guest microseconds. The default build omits the per-thread
storage, timestamps and reporting.

| Field | Observation |
| --- | --- |
| start, due | Start of the timeout budget and absolute deadline |
| arm, sleep | End of registration and entry into the final timed sleep |
| timer, step | Expiring tick and elapsed guest time since the previous tick |
| ready, dispatch | Entry into the ready queue and first scheduler selection |
| run, end | Return from Schedule and completion of descriptor cleanup |
| rc | Result before signal mask restoration and syscall restart handling |

A zero stage can mean it was skipped, e.g. readiness without a timer.
The boot CPU advances system time on ticks. Equal timestamps can hide
work within one tick. A large step measures a gap between guest clock
updates. It cannot distinguish host vCPU scheduling from interrupt
delivery or time with interrupts disabled. Likewise, dispatch to run can
include preemption. The retained tail is unsuitable for percentiles.

## 3O.2 — one budget per wait

The kernel now computes a monotonic deadline before temporary signal
mask setup, copying descriptor sets and registering readiness requests.
The wait semaphore uses that deadline even on a retry. An available
token still wins at expiry. A zero timeout still checks descriptors,
a negative poll millisecond count still waits indefinitely and a
pending unmasked signal can interrupt a finite wait. Relative
semaphore callers retain their own budgets. Equality at the deadline
now expires a blocked wait without scheduling another tick.

Both timespec layouts reject negative or out-of-range fields. Positive
fractions of a microsecond round up. Unrepresentably distant deadlines
saturate at the existing infinite sentinel. The ordinary poll test
covers immediate and tiny waits, invalid nanoseconds, finite waits,
readiness and interruption. It has no performance threshold.

### Manual deadline check

A temporary QEMU guest probe placed the same empty pipe read end in
1, 32 or 1,024 poll entries requesting POLLIN. For each count it made
13 pairs of zero and 10 ms calls, discarded the warmup pair and took
medians using CLOCK_MONOTONIC. It also checked a ready pipe with a
maximum time64 timeout. The final image ran first.

| Guest | 1 entry ms | 32 entries ms | 1,024 entries ms | 1,024 entries, zero timeout ms |
| --- | ---: | ---: | ---: | ---: |
| i686 | 10.09 → 10.06 | 10.62 → 10.48 | 16.88 → 14.46 | 6.01 → 6.00 |
| SSE2 | 10.03 → 10.09 | 10.11 → 10.19 | 16.00 → 14.07 | 6.04 → 5.96 |

With 1,024 entries the elapsed time fell by 14.4% on i686 and 12.1%
on SSE2. Cleanup after wakeup and scheduling still take time. A
deadline limits the blocking portion of a call.

## 3O.3 — where the VirtualBox mixer waited

With both diagnostic options enabled, each profile ran three pairs of
1080p30 and 1080p60 clips on a private 44.1 kHz HDA mixer at its usual
priority. These stress runs partially overlapped QEMU checks and a
build. Each mixer exits after a pair. The initial prototype retained the
last four late waits, which discarded the events of interest. The final
probe retains the four longest. The following figures cover only that
final probe, excluding the deliberate starvation test.

| Profile | Device gaps with PCM ready | Waits retained | Max late tick ms | Max ready to dispatch ms | Median dispatch to run ms | Max run to end ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| i686 | 7 | 12 | 5.39 | 0 | 12.36 | 13.48 |
| SSE2 | 2 | 12 | 4.67 | 0 | 10.01 | 6.00 |

In all 24 records, setup, ready insertion and scheduler selection
each took less than one observable clock step. Two gaps could be
matched directly to long waits using both serial logs.

- On i686 the mixer had 1,536 frames queued. It spent 0.951 ms before
  asking for 10.659 ms. The timer expired 0.264 ms late on a 1.199 ms
  tick. Selection occurred at the same timestamp as expiry. Another
  16.193 ms elapsed before execution resumed. The wait ended at
  22,506,935 µs, the HDA gap timestamp.
- On SSE2 a request for 11.610 ms expired 0.479 ms late. Execution
  resumed 5.729 ms after selection and the return path took a further
  6.004 ms. The wait ended at the HDA gap timestamp of 19,505,857 µs.
  The mixer observed the gap 0.925 ms later.
- Other gaps included an SSE2 observation interval of 60.666 ms
  already spent before polling. The stream records only the last gap
  per clip. Do not assign every gap to a wait.

On APIC guests the boot CPU updates the clock and wakes sleepers
before scheduling on that same interrupt. The existing scheduler
prefers a higher-priority ready thread. The trace shows no measurable
ready-queue delay in this sample. Keep the current scheduler, APIC
frequency, mixer priority and buffering. The time after selection can
include switching, interrupts and host descheduling. Physical hardware
and host-side timing are needed to separate these causes.

## 3O.4 and 3O.5 — two-player resize

The manual transition check observes the actual view under its window
lock, a completed paint, a cached repaint if any, and a displayed
520-pixel raster with a newer presentation timestamp. It prints
conversion and drop counts, audio progress and errors on timeout too.
All observations share the existing eight-second limit and are sampled
at roughly 10 ms intervals. A cached repaint can never pass the fresh
frame check. A missing cached repaint is permitted if a new picture
reaches the screen first.

| Guest | Geometry ms | First paint (cached) ms | Fresh ms | Dropped during resize |
| --- | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 0 | 10.6 | 51.9 | 0 |
| Hyper-V SSE2 | 0 | 10.0 | 62.0 | 0 |
| VirtualBox i686 | 0 | 11.0 | 479.2 | 15 |
| VirtualBox SSE2 | 1.0 | 32.7 | 112.5 | 0 |
| QEMU i686 | 2.0 | 13.0 | 1,131.0 | 23 |
| QEMU SSE2 | 1.0 | 11.2 | 992.7 | 21 |

Every view reached 520×300 with a 520×293 picture. On QEMU the earlier
3N investigation also saw near-immediate layout and 39–41 drops before
a fresh raster. The cached bitmap is already scaled to the new bounds.
A new raster can lag while the decoder drops late pictures to stay with
audio. Fullscreen, desktop reactivation and restoration also passed.
The intermittent 3N timeout did not recur here. Keep normal indexed
catch-up and audio deadlines. Forcing a stale picture, skipping ahead
on every size change or extending the timeout would sacrifice sync or
hide the stall without evidence of a benefit.

## 3O.6 — before and after

The baseline was 800c0e9c6. Each run used a fresh image, two vCPUs and
512 MiB per guest. Both CPU profiles ran together, one hypervisor at a
time. The timing options were off. Hyper-V used the timed mixer,
VirtualBox used HDA with null host output and QEMU TCG used emulated
HDA. These runs measure delivery inside the guest. Audible output remains untested.

The ten-second H.264/AAC clips start with 720p60 in a 640×360 window
and continue fullscreen. VirtualBox upscales fullscreen 720p to 1080p.
Window, 720p60 and 1080p60 have 600 pictures each, 1080p30 has 300.
Slow intervals exceed 1.5 frame periods. Early intervals start in the
first second after the first presentation. Steady p99 excludes them.
QEMU displayed too few pictures for that statistic.

| Guest | Case | Shown | CPU % | First ms | Total ms | Slow early | Slow later | Steady p99 ms | Gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | Window | 600 → 600 | 14.05 → 13.81 | 85.3 → 73.0 | 9899.6 → 9887.2 | 0 → 0 | 0 → 0 | 17.30 → 17.16 | 0 → 0 |
| Hyper-V i686 | 720p60 | 600 → 600 | 15.01 → 19.40 | 28.0 → 29.0 | 9842.6 → 9849.2 | 0 → 0 | 0 → 0 | 17.58 → 18.00 | 0 → 0 |
| Hyper-V i686 | 1080p30 | 300 → 300 | 16.99 → 25.02 | 46.0 → 71.5 | 9860.6 → 9888.1 | 0 → 0 | 0 → 0 | 33.70 → 34.27 | 0 → 0 |
| Hyper-V i686 | 1080p60 | 600 → 600 | 31.85 → 50.32 | 46.0 → 88.6 | 9860.6 → 9904.2 | 0 → 0 | 0 → 0 | 17.68 → 18.62 | 0 → 0 |
| Hyper-V SSE2 | Window | 600 → 600 | 11.94 → 11.62 | 73.0 → 72.6 | 9889.0 → 9887.0 | 0 → 0 | 0 → 0 | 17.05 → 17.03 | 0 → 0 |
| Hyper-V SSE2 | 720p60 | 600 → 600 | 13.39 → 16.21 | 27.0 → 29.0 | 9842.0 → 9846.0 | 0 → 0 | 0 → 0 | 17.42 → 18.01 | 0 → 0 |
| Hyper-V SSE2 | 1080p30 | 300 → 300 | 15.52 → 23.61 | 43.0 → 86.8 | 9859.0 → 9912.6 | 0 → 0 | 0 → 0 | 33.70 → 34.90 | 0 → 0 |
| Hyper-V SSE2 | 1080p60 | 600 → 600 | 28.30 → 43.90 | 45.0 → 75.0 | 9860.0 → 9898.0 | 0 → 0 | 0 → 0 | 17.66 → 18.15 | 0 → 0 |
| VirtualBox i686 | Window | 587 → 599 | 31.66 → 28.45 | 907.1 → 939.8 | 11010.7 → 11023.8 | 2 → 1 | 0 → 0 | 21.99 → 21.91 | 0 → 0 |
| VirtualBox i686 | 720p60 | 590 → 591 | 32.35 → 33.28 | 399.6 → 303.9 | 10519.2 → 10408.3 | 4 → 1 | 1 → 1 | 22.06 → 22.04 | 0 → 0 |
| VirtualBox i686 | 1080p30 | 283 → 290 | 37.06 → 42.19 | 507.3 → 791.8 | 10665.5 → 11046.7 | 3 → 5 | 0 → 0 | 43.89 → 41.83 | 0 → 0 |
| VirtualBox i686 | 1080p60 | 583 → 561 | 52.47 → 55.27 | 648.6 → 760.1 | 10864.2 → 10931.2 | 4 → 5 | 9 → 19 | 26.11 → 29.83 | 0 → 2 |
| VirtualBox SSE2 | Window | 600 → 600 | 29.96 → 26.76 | 1050.6 → 976.2 | 11165.3 → 11121.6 | 0 → 1 | 0 → 0 | 21.20 → 20.06 | 0 → 0 |
| VirtualBox SSE2 | 720p60 | 600 → 600 | 31.69 → 33.68 | 411.5 → 363.6 | 10524.4 → 10483.1 | 1 → 1 | 1 → 0 | 22.39 → 22.87 | 0 → 0 |
| VirtualBox SSE2 | 1080p30 | 290 → 287 | 36.73 → 40.41 | 584.6 → 797.9 | 10723.2 → 10965.1 | 2 → 2 | 0 → 1 | 41.94 → 43.80 | 0 → 0 |
| VirtualBox SSE2 | 1080p60 | 575 → 565 | 47.74 → 47.57 | 639.0 → 764.7 | 10781.6 → 10871.5 | 3 → 4 | 3 → 4 | 24.87 → 23.98 | 0 → 0 |
| QEMU i686 | Window | 4 → 2 | 88.00 → 88.22 | 641.4 → 676.0 | 10670.4 → 10716.9 | 1 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 720p60 | 1 → 1 | 88.87 → 89.46 | 280.0 → 311.6 | 10297.0 → 10332.5 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p30 | 1 → 1 | 82.34 → 84.56 | 410.9 → 435.9 | 10501.5 → 10496.3 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p60 | 1 → 1 | 85.86 → 88.40 | 479.9 → 477.9 | 10533.9 → 10597.8 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | Window | 3 → 5 | 88.74 → 88.42 | 620.9 → 631.3 | 10653.4 → 10662.9 | 1 → 1 | 0 → 1 | — | 0 → 0 |
| QEMU SSE2 | 720p60 | 1 → 1 | 88.74 → 89.12 | 274.3 → 286.8 | 10311.7 → 10343.4 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p30 | 1 → 1 | 82.56 → 84.59 | 423.9 → 446.0 | 10495.5 → 10535.1 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p60 | 1 → 1 | 87.14 → 87.69 | 467.9 → 450.0 | 10564.9 → 10502.4 | 0 → 0 | 0 → 0 | — | 0 → 0 |

### Mixer CPU %

Medians of three one-second trials. First five columns use 512-frame
periods at the indicated client count. Last two use one client with
shorter periods. Gaps sum all 21 shared-stream trials per profile.

| Guest | 1 | 2 | 4 | 8 | 16 | 256 | 128 | Gaps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 0.36 → 0.34 | 0.48 → 0.46 | 0.62 → 0.60 | 0.93 → 0.89 | 1.68 → 1.61 | 0.46 → 0.45 | 0.69 → 0.68 | 0 → 0 |
| Hyper-V SSE2 | 0.36 → 0.35 | 0.50 → 0.48 | 0.66 → 0.62 | 0.95 → 0.95 | 1.70 → 1.65 | 0.50 → 0.45 | 0.72 → 0.71 | 0 → 0 |
| VirtualBox i686 | 3.78 → 3.88 | 5.75 → 5.09 | 7.97 → 7.62 | 10.59 → 10.19 | 15.54 → 14.09 | 6.31 → 5.72 | 12.01 → 11.23 | 0 → 0 |
| VirtualBox SSE2 | 3.87 → 3.20 | 5.34 → 5.09 | 7.62 → 7.53 | 11.45 → 10.27 | 16.22 → 16.09 | 6.62 → 5.56 | 12.35 → 11.04 | 0 → 0 |
| QEMU i686 | 3.34 → 3.12 | 5.03 → 4.88 | 7.45 → 7.67 | 12.94 → 12.58 | 20.35 → 20.73 | 5.52 → 5.56 | 10.30 → 10.34 | 0 → 0 |
| QEMU SSE2 | 3.58 → 4.02 | 5.54 → 5.63 | 8.44 → 8.58 | 14.44 → 14.29 | 23.42 → 24.20 | 6.62 → 6.74 | 11.70 → 11.98 | 0 → 0 |

### Interpretation and repeat runs

The comparison uses the QEMU rerun. During the first final run a
separate 32-vCPU QEMU job overlapped the audio trials. That first
run recorded 55 i686 and 43 SSE2 device gaps in shared mixer trials.
Keep it as a loaded-host observation. No other QEMU guest was seen
in two-second host samples during the rerun. The rerun completed
all 42 shared mixer trials and eight video clips without a gap.
Audio advanced even when TCG could barely deliver a picture.

Across all three hypervisors both comparison builds completed 126
shared mixer trials without a gap. All 24 clips per build delivered
the expected sample count. Hyper-V displayed all 4,200 pictures on
each build. VirtualBox displayed 4,108 → 4,093 and recorded two
device gaps on final i686 1080p60, up from zero in the baseline.
The change fixes the timeout budget. It does not guarantee prompt
execution after the timer expires.

The first comparison showed substantial CPU and startup variation,
including increases over 5% on some HD clips. The following fresh
boots repeated the four video cases in reverse build order, final
first, omitting the preceding mixer trials. Columns still read
baseline → final. Compare within each pair because warmup differs.

| Guest | Case | Shown | CPU % | First ms | Steady p99 ms | Gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | Window | 600 → 600 | 14.59 → 14.15 | 71.0 → 68.0 | 17.23 → 17.14 | 0 → 0 |
| Hyper-V i686 | 720p60 | 600 → 600 | 16.40 → 15.79 | 28.0 → 28.0 | 18.33 → 18.07 | 0 → 0 |
| Hyper-V i686 | 1080p30 | 300 → 300 | 18.05 → 17.70 | 48.0 → 46.0 | 34.82 → 35.01 | 0 → 0 |
| Hyper-V i686 | 1080p60 | 600 → 600 | 34.00 → 34.12 | 61.0 → 47.3 | 19.00 → 18.99 | 0 → 0 |
| Hyper-V SSE2 | Window | 600 → 600 | 12.26 → 11.95 | 71.0 → 71.0 | 17.80 → 17.09 | 0 → 0 |
| Hyper-V SSE2 | 720p60 | 600 → 600 | 14.66 → 14.25 | 30.3 → 31.0 | 18.36 → 17.53 | 0 → 0 |
| Hyper-V SSE2 | 1080p30 | 300 → 300 | 16.30 → 16.02 | 46.1 → 44.0 | 34.66 → 34.73 | 0 → 0 |
| Hyper-V SSE2 | 1080p60 | 600 → 600 | 30.11 → 30.55 | 49.0 → 65.0 | 18.82 → 18.84 | 0 → 0 |
| VirtualBox i686 | Window | 600 → 600 | 29.49 → 32.26 | 1315.2 → 1384.6 | 21.77 → 21.98 | 0 → 0 |
| VirtualBox i686 | 720p60 | 600 → 592 | 29.30 → 31.66 | 362.3 → 406.4 | 21.94 → 22.05 | 0 → 0 |
| VirtualBox i686 | 1080p30 | 291 → 300 | 34.80 → 32.66 | 617.7 → 583.0 | 40.84 → 42.69 | 0 → 0 |
| VirtualBox i686 | 1080p60 | 586 → 589 | 45.38 → 42.50 | 593.6 → 528.8 | 23.92 → 23.14 | 0 → 0 |
| VirtualBox SSE2 | Window | 600 → 600 | 27.68 → 30.13 | 1316.3 → 1337.8 | 21.14 → 22.01 | 0 → 0 |
| VirtualBox SSE2 | 720p60 | 595 → 593 | 28.40 → 29.42 | 326.3 → 366.2 | 22.07 → 22.14 | 0 → 0 |
| VirtualBox SSE2 | 1080p30 | 297 → 289 | 33.56 → 31.85 | 509.5 → 524.9 | 40.77 → 39.91 | 0 → 0 |
| VirtualBox SSE2 | 1080p60 | 581 → 584 | 40.93 → 38.19 | 562.2 → 478.3 | 24.85 → 22.96 | 0 → 0 |

The large increases in HD playback CPU did not recur. Hyper-V 1080p60
CPU moved by +0.4% on i686 and +1.5% on SSE2 in the repeat. Its SSE2
first picture still took longer in both comparisons (45 → 75 and
49 → 65 ms). Track that separately in item 203. All Hyper-V pictures
were shown. VirtualBox displayed 4,150 → 4,147 pictures, with no gaps
on either build. Its window CPU rose in the repeat after falling in the
first comparison. Some repeat runs shared the host with an unrelated
four-vCPU QEMU job. These measurements do not establish a general
playback speedup or a consistent increase above 5% in playback CPU.

QEMU's single-client SSE2 result rose in the short trials. In fresh
boots after the deadline probe and two-player checks, three five-second
trials per client count with `/boot/mixcheck --steady` showed no such
increase. Median CPU with one and eight clients respectively was
4.26 → 3.69% and 14.74 → 14.12% on i686, 4.46 → 4.12% and
17.11 → 16.22% on SSE2. All 24 trials had zero gaps. Both builds
passed the additional transition checks. Final i686 and SSE2 fresh
frames took 2.66 and 1.51 seconds respectively in these boots.

### Checks and size

The short suites passed on both profiles on all three hypervisors,
including CPU state, indexed recovery, resampling, two-player transitions,
background completion, playlist and tail handling, isolated starvation
and mixer replacement on HDA. These checks overlapped other work.
They recorded one empty timed queue on Hyper-V i686, one VirtualBox
SSE2 device gap and one QEMU SSE2 device gap during the four clips.
VirtualBox i686 also reported a gap during transitions. All clips still
completed the intended sample count. Passing these checks establishes
functional progress. Gaps remain possible under load.

The 16 i686 and 13 SSE2 CTests passed, covering poll, signals, image,
hardware, memory, remap, swap, bitmap access, CPU state and instruction
checks, including pre-SSE2 CPU models. All 22 deterministic size checks
passed. The kernel grew from 690,404 to 691,720 bytes (+0.19%).
Root trees stayed at 31,359,901 and 33,087,721 bytes and ISOs at
32,591,872 and 34,320,384 bytes respectively. No new dependency,
resident worker or normal CI benchmark was added.

## Reproduce outside CI

Use the [Stage 3M manual commands](playback-overload.md#reproduce) for
both CPU profiles at 800c0e9c6 and 610f09835. Use fresh guests for
benchmarks and short checks. The pacecheck and mixcheck programs used
for the comparison were byte-identical across versions per profile.
Keep both serial logs. After starting appserver in a disposable pacing
image, the playback-only recheck is `/boot/pacecheck` on HDA and
`/boot/mixcheck --pace` on the timed mixer.

For the VirtualBox investigation rebuild the kernel and its modules
together with `-DSYLLABLE_POLL_TIMINGS=ON -DSYLLABLE_HDA_TIMINGS=ON`.
In the guest after starting appserver run the following separately from
the normal host verifier.

```sh
/boot/mixcheck --events
for i in 1 2 3
do
    PACE_HD=1 /boot/mixtrace --trace
done
```

Exclude the intentional starvation in the events check. Match the
mixtrace thread's poll end, HDA gap and refill timestamps across the two
serial logs. Reconfigure both options OFF and rebuild before measuring
release behavior. See [item 203](open-items.md) for the remaining work.
