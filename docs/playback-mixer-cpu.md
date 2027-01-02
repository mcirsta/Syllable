# Stage 3Q — shared mixer CPU cost

[Stage 3P](playback-refill.md) removed most large jumps in observed
HDA position on VirtualBox, but the installed one-client mixer cost
about 0.8 percentage points more guest CPU. In those matched boots
the VirtualBox HDA byte counts and interrupt vector 0x35 counts were
identical across revisions for each CPU profile. The driver was
already receiving completion interrupts before the mixer used them.

## 3Q.1 and 3Q.2 — measuring a refill

The private mixtrace program counts waits, client socket events,
timeouts, requests, PCM submissions, hardware position queries,
client clock publications and output writes. It samples getrusage
twice per device session. Switches are voluntary switches of the
mixer thread. CPU per write divides that thread's charged time by
successful output periods in a passing test, including session work
after device open. Guest CPU includes all threads across two vCPUs.
A wait can return several events or complete without blocking.

The timer and interrupt runs used the same private mixer, 44.1 kHz
HDA and 512-frame periods. Each invocation ran five seconds with
one client and then eight. Each profile ran interrupt, timer, timer,
interrupt in one boot. The initial comparison used the 3P refill
logic. Means of the two one-client trials follow. Each wrote 431
periods and had zero gaps.

| Build | Wake source | Guest CPU % | Mixer µs/write | Switches | Position reads | Clock publications |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| i686 | Timer | 2.77 | 484 | 833 | 1,699 | 2,132 |
| i686 | HDA | 3.43 | 582 | 817 | 1,725 | 2,158 |
| SSE2 | Timer | 2.79 | 504 | 840 | 1,697 | 2,130 |
| SSE2 | HDA | 3.96 | 683 | 814 | 1,722 | 2,155 |

Interrupts cost more per write even with fewer voluntary switches.
Both paths sampled position roughly four times per period. Each HDA
query reads the device position register under the stream lock.
A position change can require updating every active client's clock.
These measurements identify redundant work. They cannot attribute
all of the extra time to any one virtual device access or scheduler
operation.

## 3Q.3 — fewer position reads

The mixer used to sample at the top of each loop and again after
each blocking wait. The new loop handles a socket-only wake using
the current sample while the device is above the two-period target
and the HDA wait is armed. Each request still updates its own client.
Time spent handling requests counts against the original deadline.
A timeout or device event triggers a fresh position check.

After a full write into a running queue with more than one and at
most two periods left, add the submitted period to the queue at the
sample time. Leave the played count and timestamp alone. The result
exceeds the refill threshold, so the mixer gets a fresh position
before the next normal write. Priming, low queues, drain, timed sinks
and backends without notifications retain explicit resampling.
The driver, hardware queue depth, late-peer reserve, backpressure
threshold and scheduling policy are unchanged.

In the private HDA comparison after this change, one client averaged
447 position reads and 880 publications on i686 and 445 reads and 878
publications on SSE2 for 431 writes. With eight clients, about 470
reads and 7,200 publications replaced about 4,000 and 35,000. These
counts compare separate boots. The final installed tests below
measure the cost including the client side.

## 3Q.4 and 3Q.5 — conditional experiments

- In a second control run, the private mixer registered the HDA writer
  for input only. This exercises the extra descriptor and VFS operations
  without subscribing to output progress. The test ran registration,
  timer and interrupt modes, then repeated them in reverse. One-client
  CPU with registration versus the timer alone averaged 3.270% versus
  3.805% on i686 and 3.755% versus 3.515% on SSE2. Registration
  alone did not produce a consistent penalty. The kernel poll path stays unchanged.
- With eight writers the faster loop often slept more times waiting
  for socket requests. A prototype omitted sockets awaiting a pending
  Push reply. Average voluntary switches rose from 2,293 to 2,326
  on i686 and 2,201 to 2,418 on SSE2. The CPU result varied across
  profiles and loads. Keeping all sockets in the wait also preserves
  prompt handling of disconnects. The prototype was discarded.

## 3Q.6 — release comparisons

### Does HDA still improve refill timing?

On the final build, the manual VirtualBox player ran the two
ten-second 1080p clips at 30 and 60 fps in each of four passes.
Each boot used interrupts, timer, timer, interrupts. Values below
read timer → interrupts regardless of order. A jump counts an observed
advance larger than one period. The sampling frequency also changes,
so compare gaps and frame delivery alongside this count.

| Profile | Position jumps | Audio gaps | Position reads | Mixer µs/write | Guest CPU % | Pictures shown |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| i686 | 166 → 4 | 0 → 0 | 9,903 → 3,520 | 1,025 → 882 | 38.04 → 39.42 | 1,751 → 1,755 |
| SSE2 | 138 → 7 | 1 → 0 | 9,943 → 3,534 | 887 → 703 | 35.43 → 36.84 | 1,775 → 1,758 |

Both modes wrote 3,448 periods per profile. Jumps fell 96.4% overall.
The timer-only SSE2 gap occurred with PCM available after a wait
returned 12.90 ms late. Interrupts reduced mixer time per write but
the whole guest used about 1.4 percentage points more CPU in this
video comparison. Both profiles still used the timeout fallback.

### Full 3P → 3Q comparison

Release images compare c51485d81 with f720c49bf. The installed HDA
mixer and the Hyper-V private timed sink used the ordinary binaries.
The two builds ran together per hypervisor with two vCPUs and 512 MiB
per guest. The host was shared and some diagnostic work overlapped
guest runs. See the [3P setup](playback-refill.md)
for the video fixtures. The 30 fps clips contain 300 pictures and the
60 fps clips contain 600 each. Slow intervals exceed 1.5 frame periods.
The first second counts as early. QEMU TCG displayed too few pictures
for meaningful steady-state percentiles.

| Guest | Case | Shown | CPU % | First ms | Total ms | Slow early | Slow later | Steady p99 ms | Gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | Window | 600 → 600 | 14.14 → 14.22 | 84.0 → 84.8 | 9898.9 → 9899.9 | 0 → 0 | 0 → 0 | 17.10 → 17.12 | 0 → 0 |
| Hyper-V i686 | 720p60 | 600 → 600 | 16.10 → 16.22 | 30.1 → 29.0 | 9843.9 → 9844.0 | 0 → 0 | 0 → 0 | 17.59 → 17.60 | 0 → 0 |
| Hyper-V i686 | 1080p30 | 300 → 300 | 17.55 → 17.21 | 45.0 → 44.0 | 9860.8 → 9859.0 | 0 → 0 | 0 → 0 | 35.49 → 33.67 | 0 → 0 |
| Hyper-V i686 | 1080p60 | 600 → 600 | 32.70 → 32.77 | 51.0 → 53.0 | 9865.8 → 9868.0 | 0 → 0 | 0 → 0 | 19.51 → 17.70 | 0 → 0 |
| Hyper-V SSE2 | Window | 600 → 600 | 11.96 → 12.06 | 71.0 → 74.0 | 9885.4 → 9888.8 | 0 → 0 | 0 → 0 | 17.03 → 17.14 | 0 → 0 |
| Hyper-V SSE2 | 720p60 | 600 → 600 | 14.48 → 14.49 | 29.0 → 29.0 | 9843.4 → 9843.8 | 0 → 0 | 0 → 0 | 17.40 → 17.77 | 0 → 0 |
| Hyper-V SSE2 | 1080p30 | 300 → 300 | 15.70 → 15.67 | 43.0 → 46.0 | 9858.4 → 9861.8 | 0 → 0 | 0 → 0 | 33.92 → 33.74 | 0 → 0 |
| Hyper-V SSE2 | 1080p60 | 600 → 600 | 28.93 → 29.05 | 44.9 → 46.0 | 9858.4 → 9861.8 | 0 → 0 | 0 → 0 | 18.76 → 17.73 | 0 → 0 |
| VirtualBox i686 | Window | 589 → 594 | 30.06 → 28.24 | 879.4 → 925.6 | 10980.3 → 11020.8 | 3 → 3 | 0 → 0 | 19.92 → 19.92 | 0 → 0 |
| VirtualBox i686 | 720p60 | 593 → 592 | 28.42 → 27.63 | 370.7 → 355.0 | 10474.5 → 10451.4 | 3 → 1 | 0 → 1 | 20.70 → 20.81 | 0 → 0 |
| VirtualBox i686 | 1080p30 | 287 → 295 | 33.90 → 31.78 | 579.7 → 653.1 | 10700.5 → 10763.4 | 1 → 2 | 0 → 0 | 40.71 → 38.92 | 0 → 0 |
| VirtualBox i686 | 1080p60 | 583 → 581 | 44.65 → 40.86 | 562.7 → 528.3 | 10690.5 → 10631.7 | 5 → 3 | 8 → 6 | 25.27 → 25.87 | 0 → 0 |
| VirtualBox SSE2 | Window | 599 → 592 | 30.34 → 26.93 | 1037.8 → 886.3 | 11151.6 → 10976.9 | 2 → 1 | 0 → 0 | 19.92 → 19.11 | 0 → 0 |
| VirtualBox SSE2 | 720p60 | 593 → 600 | 28.28 → 26.62 | 399.3 → 380.4 | 10495.2 → 10468.2 | 2 → 2 | 0 → 0 | 19.93 → 19.92 | 0 → 0 |
| VirtualBox SSE2 | 1080p30 | 288 → 299 | 33.76 → 29.60 | 606.5 → 595.6 | 10753.1 → 10778.1 | 3 → 2 | 0 → 0 | 41.71 → 39.85 | 0 → 0 |
| VirtualBox SSE2 | 1080p60 | 585 → 581 | 41.63 → 36.10 | 596.6 → 502.0 | 10756.1 → 10600.7 | 4 → 2 | 1 → 2 | 22.83 → 22.85 | 0 → 0 |
| QEMU i686 | Window | 2 → 2 | 89.03 → 88.77 | 643.9 → 666.1 | 10709.1 → 10718.8 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 720p60 | 1 → 2 | 88.59 → 88.56 | 300.9 → 278.9 | 10328.4 → 10298.4 | 0 → 1 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p30 | 1 → 1 | 84.63 → 83.93 | 411.9 → 424.9 | 10458.0 → 10542.6 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p60 | 1 → 1 | 87.44 → 87.67 | 498.7 → 461.6 | 10590.0 → 10517.5 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | Window | 2 → 6 | 88.99 → 88.65 | 630.3 → 646.1 | 10701.4 → 10674.2 | 0 → 1 | 0 → 2 | — | 0 → 0 |
| QEMU SSE2 | 720p60 | 1 → 1 | 88.81 → 88.93 | 287.0 → 279.9 | 10303.9 → 10298.5 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p30 | 1 → 1 | 85.25 → 83.34 | 435.9 → 440.9 | 10548.9 → 10585.2 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p60 | 1 → 1 | 87.95 → 87.79 | 495.0 → 470.7 | 10607.5 → 10538.6 | 0 → 0 | 0 → 0 | — | 0 → 0 |

### Mixer CPU %

Medians of three one-second trials. First five columns use 512-frame
periods at the indicated client count. Last two use one client with
shorter periods. Gaps sum all 21 shared-stream trials per profile.

| Guest | 1 | 2 | 4 | 8 | 16 | 256 | 128 | Gaps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 0.35 → 0.35 | 0.49 → 0.47 | 0.60 → 0.59 | 0.89 → 0.87 | 1.61 → 1.56 | 0.45 → 0.46 | 0.67 → 0.66 | 0 → 0 |
| Hyper-V SSE2 | 0.37 → 0.35 | 0.49 → 0.46 | 0.60 → 0.59 | 0.93 → 0.87 | 1.68 → 1.66 | 0.46 → 0.46 | 0.75 → 0.69 | 0 → 0 |
| VirtualBox i686 | 4.25 → 3.15 | 6.08 → 4.83 | 7.96 → 6.62 | 11.25 → 11.00 | 17.48 → 15.91 | 7.80 → 5.44 | 14.83 → 10.20 | 0 → 0 |
| VirtualBox SSE2 | 4.45 → 3.41 | 6.20 → 4.94 | 8.71 → 7.00 | 13.34 → 10.77 | 20.23 → 15.71 | 8.53 → 5.58 | 14.64 → 10.52 | 0 → 0 |
| QEMU i686 | 3.43 → 3.23 | 5.08 → 4.96 | 8.10 → 8.08 | 13.17 → 12.23 | 20.96 → 21.28 | 5.98 → 5.82 | 11.84 → 11.06 | 0 → 0 |
| QEMU SSE2 | 3.84 → 3.65 | 5.96 → 5.54 | 9.04 → 8.72 | 14.56 → 13.78 | 23.93 → 23.61 | 6.46 → 6.59 | 12.86 → 12.57 | 0 → 0 |

All 48 clips returned the expected audio sample count with zero
reported gaps. The 252 one-second shared mixer trials also had zero
gaps. The average CPU below gives each of the eight clips equal weight.

- VirtualBox displayed 4,117 → 4,134 of 4,200 pictures. Average CPU
  was 33.88% → 30.97% and slow intervals fell from 32 to 25.
  Both 1080p60 runs displayed slightly fewer pictures. First-picture
  times varied. The i686 1080p30 case started 73.4 ms later, while
  SSE2 1080p60 started 94.6 ms earlier. All fourteen one-second
  shared mixer CPU medians fell. In particular the 128-frame case
  went from 14.83% to 10.20% on i686 and 14.64% to 10.52% on SSE2.
- Hyper-V displayed all 4,200 pictures in each run, with zero slow
  intervals and average CPU within 0.02 percentage points. It uses
  timed output and does not exercise hardware readiness.
- QEMU TCG displayed 10 → 15 of 4,200 pictures, averaging 87.59% →
  87.21% CPU. It remains a functional overload test. At one client
  and 512 frames CPU fell on both profiles.

### Longer VirtualBox check against 3O

The pre-interrupt control uses 3df5dc64f. Each cell compares two
disposable guests running the same profile concurrently, taking the
median of three five-second trials with 512-frame periods. Each pair
has its own baseline. The first column reproduces the matched results
from the 3P report. The intermediate 3Q build used separate resample
call sites for writes and drains. The final build shares this code to
avoid an extra 4 KiB in the SSE2 executable. SSE2 went first for the
intermediate comparison and i686 first for the final one.

| Profile | Clients | 3O → 3P CPU % | 3O → intermediate CPU % | 3O → final CPU % |
| --- | ---: | ---: | ---: | ---: |
| i686 | 1 | 3.03 → 3.85 | 3.49 → 3.26 | 3.13 → 2.72 |
| i686 | 8 | 10.94 → 11.96 | 10.93 → 11.91 | 12.23 → 10.80 |
| SSE2 | 1 | 3.12 → 3.96 | 3.43 → 2.82 | 3.08 → 2.84 |
| SSE2 | 8 | 10.70 → 12.56 | 10.88 → 10.90 | 10.66 → 11.04 |

All 48 five-second trials in the two new comparisons had zero gaps.
The final matched one-client medians were 13.1% lower on i686 and
7.8% lower on SSE2 than their 3O controls. At eight clients i686 was
11.7% lower and SSE2 was 3.6% higher. All four passed the 5% limit.
The i686 eight-client baseline itself varied considerably, so the
percentage improvement may not repeat. Keep measuring multi-client
switches and host load. No exception or budget update was needed.

### Functional checks and footprint

Both i686 and SSE2 passed the short manual checks in QEMU, VirtualBox
and Hyper-V. These covered resampling, events, recovery on HDA, indexed
catch-up, fallback, background and minimized playback, resizing and
player transitions. All 24 diagnostic clips delivered the expected
samples with zero reported gaps. All six transition checks also had
zero gaps. QEMU produced a new picture after resize in 1.95 and 1.53
seconds with the existing eight-second timeout. Intermittent stalls
and the 3P transition gaps remain under observation in item 203.

Both QEMU builds also passed direct PCM checks with a signal during
a blocked write, mixer arithmetic, shared-area access, message bounds,
controls, server death, pause without wakeups and idle exit. The
focused CTest runs passed 16 tests on i686 and 13 on SSE2, including
poll and signals, CPU state, instruction checks, memory, remapping,
swap, bitmap access, hardware and images. A VirtualBox diagnostic
launch failed attaching a disk while other guest checks were finishing.
Fresh disposable guests passed the full comparison.

All 22 deterministic size checks passed. The installed audiod stayed
at 26,128 bytes on each profile. The i686 root and ISO stayed at
31,363,997 and 32,595,968 bytes. SSE2 stayed at 33,087,721 and
34,320,384. The kernel stayed at 691,720 bytes. Both kernel timing
options were off. No benchmark was added to CI.

### Reproduce

Use the [manual guest procedure](playback-overload.md#reproduce) for
bench and short runs. Use the same profiles, media, guest memory and
vCPU count for each revision. On a disposable HDA guest running
appserver, run each of the private modes twice in reverse order on the
second pass. Use the first command on the installed service for the
release comparison. Stop unrelated guest work when measuring CPU.

```sh
/boot/mixcheck --steady
/boot/mixtrace --refill
PACE_TIMER=1 /boot/mixtrace --refill
PACE_REGISTER=1 /boot/mixtrace --refill
PACE_HD=1 /boot/mixtrace --trace
PACE_TIMER=1 PACE_HD=1 /boot/mixtrace --trace
```

The diagnostic-only commit ae381a564 keeps the 3P event loop for
comparison. The registration control asks for input readiness on the
output handle. It covers descriptor setup, without installing an HDA
write waiter. The final mixer also reuses samples when this control is
armed. Use the diagnostic-only commit to isolate registration cost.
