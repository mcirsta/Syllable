# Stage 3S — HDA command recovery

A PCM underrun stops the stream. The next write must reprogram its
format, which sends commands to the codec. A missed response during
that restart used to leave the controller marked failed, even when
the interrupt had already consumed the response. A fresh mixer could
then fail to open the same device.

## 3S.1 and 3S.2 — reproduce the failure

The timing build counts codec submissions, response interrupts, matched
replies, format programming attempts and expired waits. It records
the longest submission-to-consumption time in guest microseconds.
These counters accumulate per controller. The driver prints a snapshot
on writer close. They are separate from PCM completion interrupts.
The release module contains neither the counters nor the test hooks.

On the previous timeout path, deliberately withholding a wakeup in
QEMU returned EIO from the first SET_FORMAT on both profiles. Both
logs showed 28 commands, 28 interrupts, 28 replies, one wait expiry
and **zero commands pending**. This demonstrates a false timeout.
The [3R failure](playback-readiness.md) had no command trace, so the
same cause cannot be established for that run.

## 3S.3 — decide from the response

The existing 50 ms semaphore wait remains. The command spinlock
serializes interrupt acknowledgement, the result and the response
ring. On expiry the driver checks for overrun, checks the command
count and consumes unread entries once if a reply is outstanding.
An unsolicited response or one for a different codec cannot retire
the command. A completed command succeeds even if the wakeup was late.
An overrun or other wait error still fails. Command status is separate
from the returned value because zero can be a valid response.

## 3S.4 — bound the reset

Only a genuinely missing stream format command can initiate recovery.
The writer already holds the device mutex. Recovery checks that DMA
stopped, then quiesces the command engines, resets the controller and
rediscovers the codec once. It requires the same codec address, ID,
routes and rates. A suspended, interrupted or errored stream cannot
start this reset. No reset happens inside the interrupt handler.

- During initial setup the driver can program the format one more
  time. There is no existing playback timeline to preserve.
- During an established stream the writer receives EIO. The driver
  marks the old stream interrupted and wakes waiters. The installed
  mixer exits, the on-demand service can open the same controller and
  the player uses its existing one reconnect per open or seek. Raw PCM
  clients have to reopen their own writer.
- Discovery and the startup retry cannot recursively trigger another
  reset. A failed reset, changed endpoint or failed retry leaves the
  controller unavailable until successful rediscovery. Discovery at
  initial boot and whole-system resume are separate paths.

### Fault tests

Each disposable boot suppresses a wakeup, leaves a reply unread,
withholds a command during CLEAR, withholds one during the next open,
then stalls the feeder for 120 ms after one second of real playback
and withholds the restart command. Finally a 128-frame test writer
simulates a silent codec through rediscovery. The test deliberately
leaves this guest without a working device. No test ioctl is exposed.

| Guest | Commands | Reply IRQs | Replies | Longest µs | Player time before / reconnect / after (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| QEMU i686 | 123 | 118 | 118 | 50,478 | 219 / 1,003 / 1,511 |
| QEMU SSE2 | 123 | 118 | 118 | 50,170 | 220 / 1,003 / 1,505 |
| VirtualBox i686 | 501 | 496 | 496 | 50,755 | 240 / 1,010 / 1,518 |
| VirtualBox SSE2 | 501 | 496 | 496 | 50,348 | 236 / 1,010 / 1,519 |

Each run had seven expired waits. Two completed without resetting
the controller, three missing replies led to successful recovery
and two were the original and discovery commands in the permanent
failure case. Each log showed nine format attempts and one mixer
exit with status 1. The times measure media position. They do not measure outage length.
The test requires exactly one player reconnect, the same device,
another 500 ms of audio and a new displayed picture.

One QEMU i686 run during compilation logged controller recovery
but missed the combined audio and fresh-picture deadline. Both
profiles passed without concurrent builds at the same eight-second
limit. Separate QEMU and VirtualBox builds also passed paused and
active suspend/resume on both profiles. These are driver callbacks
on emulated devices. Physical controllers and whole-system sleep
remain in [item 203](open-items.md).

## 3S.5 — VirtualBox continuity

The short diagnostic run used the normal driver and the instrumented
mixer on eight ten-second video cases per hypervisor. Both VirtualBox
profiles used 44.1 kHz HDA and the null backend. The refill deadline
is separate from the codec command wait. A refill wait can expire
without a gap if there is still queued audio.

| VirtualBox | Refill signals | Expired waits | Longest late wait µs | Video audio gaps |
| --- | ---: | ---: | ---: | ---: |
| i686 | 3,358 | 110 | 3,654 | 0 |
| SSE2 | 3,367 | 114 | 808 | 0 |

All six short checks passed. There were no gaps in the 24 diagnostic
clips. The runs also checked desktop changes, player progress under
memory pressure and mixer restart on HDA.

The ordinary VirtualBox SSE2 1080p30 benchmark recorded one device
underrun. There was no client starvation, empty stop, codec timeout
or mixer exit. It drained all 441,000 frames. A missed codec response
and an empty DMA queue require different evidence. The refill trace
from the separate diagnostic run cannot date this interruption.

### Five-minute release runs

With the ordinary drivers each player and two shared PCM peers
drained the exact sample counts. Each player displayed 9,000 frames.
Drift is the change in mean frame age on the audio timeline. Worst
is the maximum observed frame age. The last column subtracts block
cache growth from the change in guest memory use. For sampling
windows and the intentional 2% Hyper-V clock skew see
[3R](playback-readiness.md). The six guests ran together. The
five-second host samples around this run averaged 15.83% CPU
and reached 32.94%. The minimum available RAM was 1,786 MiB.

| Guest | Shown | Guest CPU % | Drift ms | Worst ms | Gaps player / peers | Reconnects | Other KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 9000 | 2.0 | 0.2 | 35.2 | 0/0/0 | 0 | 184 |
| Hyper-V SSE2 | 9000 | 1.9 | 0.6 | 35.2 | 0/0/0 | 0 | 184 |
| VirtualBox i686 | 9000 | 11.0 | -0.4 | 37.4 | 0/0/0 | 0 | 184 |
| VirtualBox SSE2 | 9000 | 11.2 | -0.4 | 37.1 | 0/0/0 | 0 | 176 |
| QEMU i686 | 9000 | 39.9 | -0.1 | 36.6 | 0/0/0 | 0 | 284 |
| QEMU SSE2 | 9000 | 40.5 | 0.7 | 40.6 | 0/0/0 | 0 | 280 |

## 3S.6 — performance and verification

The comparison uses Release images from `94652da3a` and `e67324ae3`.
Both profiles ran together with two vCPUs and 512 MiB per guest,
one hypervisor at a time for the performance comparison. The four
ten-second video cases per profile use the same [3R test setup](playback-readiness.md).
Window means 720p60 in a window. The other cases are fullscreen.
First and total times are milliseconds. Slow intervals exceed
1.5 frame periods. Early covers the first second. TCG displays too
few HD frames to interpret a steady p99.

The initial QEMU baseline was an outlier. Each profile reported one
gap during 1080p30. The 21 shared mixer trials per profile reported
370 gaps on i686 and 339 on SSE2, including both device underruns
and client starvation. The same disks completed an isolated repeat
with zero gaps. The tables compare that repeat against a separate
post-change run. The original observation remains open. The data
do not establish why the first run differed.

The host was doing other work. The CPU percentages below are guest
measurements. The earlier host CPU level was not recorded. The
sequential results cannot establish a change in CPU cost on their own.

| Guest | Frames of 4,200 | Average guest CPU % | Slow intervals | Audio gaps |
| --- | ---: | ---: | ---: | ---: |
| Hyper-V | 4,200 → 4,200 | 23.10 → 20.63 | 0 → 0 | 0 → 0 |
| VirtualBox | 4,137 → 4,134 | 30.88 → 31.12 | 16 → 19 | 0 → 1 |
| QEMU TCG | 10 → 8 | 87.67 → 91.62 | 0 → 0 | 0 → 0 |

All 48 clips returned the expected audio counts. The averages weight
all eight cases equally. The main 252 shared mixer trials had no gaps.
In QEMU the one-client 512-frame median rose from 3.50% to 5.09%
on i686 and from 4.04% to 5.76% on SSE2. Direct PCM measurements
also rose. Hyper-V uses the same timed output and no HDA device on
either image, so its CPU decrease cannot be credited to this change.

### Same-time comparisons under host load

The previous [3R comparison](playback-readiness.md) ended at guest
CPU averages of 87.13% on QEMU, 31.25% on VirtualBox and 18.80% on
Hyper-V. Even an unchanged disk varied across runs. To check the
QEMU increase, the same i686 profile ran on the old and new disks
concurrently, then the SSE2 pair ran with launch order reversed.
The VirtualBox SSE2 pair repeated the profile with the device gap.
Only two VMs ran at once during these comparisons. Sampling the
whole host every five seconds gave the figures below. These figures
include the tested guests and other work, so there is no subtraction
of host CPU from guest CPU.

| Host interval | Samples | Average CPU | Peak CPU | Minimum available RAM |
| --- | ---: | ---: | ---: | ---: |
| QEMU pairs | 36 | 20.26% | 33.47% | 2,866 MiB |
| VirtualBox SSE2 pair | 21 | 9.91% | 16.73% | 2,044 MiB |
| VirtualBox SSE2 repeat | 21 | 6.98% | 16.97% | 2,638 MiB |

Each mixer case uses the median of three one-second trials. Mean
mixer CPU gives the seven medians equal weight. Video CPU averages
four clips per profile. A paired run controls for much of the
background activity but the guests still compete for host resources.

| Same-time pair | Direct CPU % | One shared client, 512 frames % | Mean mixer CPU % | Video CPU % | Video gaps |
| --- | ---: | ---: | ---: | ---: | ---: |
| QEMU i686 | 1.03 → 1.05 | 3.52 → 3.38 | 10.27 → 10.32 | 87.49 → 87.28 | 0 → 0 |
| QEMU SSE2 | 0.98 → 0.99 | 4.08 → 3.96 | 11.06 → 10.98 | 87.80 → 87.00 | 0 → 0 |
| VirtualBox SSE2 | 1.45 → 1.00 | 3.29 → 2.53 | 8.39 → 8.34 | 29.45 → 29.02 | 0 → 0 |
| VirtualBox SSE2 repeat | 1.32 → 1.04 | 3.55 → 3.16 | 8.57 → 8.62 | 29.90 → 30.42 | 0 → 0 |

The large sequential QEMU increase did not recur. Every paired
QEMU mixer median was within 5% of its baseline and neither profile
reported a gap. These results are consistent with sensitivity to
host conditions. They do not prove a specific cause for the earlier
measurements.

The VirtualBox SSE2 1080p30 gap did not recur in the first
same-time comparison. That pair displayed 295 → 292 pictures at
1080p30. The short-period mixer medians rose even though they had
fallen in the sequential runs. The last pair requested the new VM
first to check for a repeatable effect.

| VirtualBox SSE2 | 256 frames CPU % | 128 frames CPU % |
| --- | ---: | ---: |
| Sequential | 5.97 → 5.42 | 11.02 → 10.23 |
| Concurrent | 4.84 → 5.77 | 9.54 → 11.64 |
| Concurrent repeat | 5.73 → 5.36 | 10.79 → 10.31 |

The repeat showed no gaps and displayed 292 → 295 pictures at
1080p30. The short-period increases reversed. At 16 clients the
first pair measured 17.20% → 15.54% and the second measured
16.08% → 18.72%. Individual changes above 5% varied in direction.
Across both paired comparisons the mean mixer CPU difference stayed
within 0.06 percentage points. Neither a repeatable CPU regression nor
a connection between the single gap and command recovery emerged.
Stage 3S.5 therefore leaves buffering, thread priority, refill timing
and the 50 ms command wait unchanged. Continue to track the intermittent
device gap and cost of multi-client mixing in [item 203](open-items.md).

### Sequential video results

| Guest | Case | Shown | CPU % | First ms | Total ms | Slow early | Slow later | Steady p99 ms | Gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | Window | 600 → 600 | 22.05 → 14.84 | 124.1 → 92.1 | 9942.1 → 9906.8 | 0 → 0 | 0 → 0 | 17.19 → 17.27 | 0 → 0 |
| Hyper-V i686 | 720p60 | 600 → 600 | 24.65 → 18.63 | 59.0 → 31.0 | 9874.0 → 9847.5 | 0 → 0 | 0 → 0 | 18.12 → 17.99 | 0 → 0 |
| Hyper-V i686 | 1080p30 | 300 → 300 | 19.12 → 19.17 | 66.0 → 50.5 | 9880.0 → 9865.0 | 0 → 0 | 0 → 0 | 33.94 → 33.83 | 0 → 0 |
| Hyper-V i686 | 1080p60 | 600 → 600 | 32.34 → 34.68 | 51.0 → 54.2 | 9866.0 → 9870.7 | 0 → 0 | 0 → 0 | 17.66 → 17.66 | 0 → 0 |
| Hyper-V SSE2 | Window | 600 → 600 | 18.60 → 12.73 | 113.6 → 79.0 | 9933.0 → 9894.0 | 0 → 0 | 0 → 0 | 17.30 → 17.27 | 0 → 0 |
| Hyper-V SSE2 | 720p60 | 600 → 600 | 21.83 → 16.84 | 49.2 → 30.0 | 9865.8 → 9847.0 | 0 → 0 | 0 → 0 | 18.06 → 17.96 | 0 → 0 |
| Hyper-V SSE2 | 1080p30 | 300 → 300 | 17.30 → 17.55 | 52.2 → 46.0 | 9868.1 → 9865.1 | 0 → 0 | 0 → 0 | 33.83 → 34.02 | 0 → 0 |
| Hyper-V SSE2 | 1080p60 | 600 → 600 | 28.90 → 30.59 | 47.0 → 47.0 | 9861.8 → 9862.0 | 0 → 0 | 0 → 0 | 17.63 → 17.82 | 0 → 0 |
| VirtualBox i686 | Window | 600 → 600 | 28.07 → 28.25 | 893.4 → 931.2 | 11046.1 → 11032.8 | 1 → 0 | 0 → 0 | 19.94 → 19.06 | 0 → 0 |
| VirtualBox i686 | 720p60 | 595 → 592 | 27.66 → 27.43 | 355.5 → 347.7 | 10450.3 → 10430.1 | 2 → 2 | 0 → 0 | 19.83 → 19.97 | 0 → 0 |
| VirtualBox i686 | 1080p30 | 292 → 292 | 31.18 → 32.38 | 551.8 → 550.9 | 10663.5 → 10693.2 | 2 → 2 | 0 → 0 | 38.83 → 38.66 | 0 → 0 |
| VirtualBox i686 | 1080p60 | 583 → 581 | 41.03 → 40.79 | 483.2 → 520.9 | 10593.0 → 10630.3 | 2 → 3 | 2 → 2 | 23.79 → 23.81 | 0 → 0 |
| VirtualBox SSE2 | Window | 600 → 597 | 26.54 → 26.84 | 962.2 → 906.8 | 11053.0 → 11002.3 | 0 → 2 | 0 → 0 | 19.79 → 19.10 | 0 → 0 |
| VirtualBox SSE2 | 720p60 | 599 → 592 | 26.50 → 26.54 | 348.4 → 321.9 | 10440.2 → 10417.4 | 3 → 2 | 0 → 0 | 19.04 → 20.00 | 0 → 0 |
| VirtualBox SSE2 | 1080p30 | 287 → 292 | 29.75 → 30.09 | 513.1 → 553.0 | 10642.7 → 10693.3 | 2 → 2 | 0 → 0 | 38.75 → 38.86 | 0 → 1 |
| VirtualBox SSE2 | 1080p60 | 581 → 588 | 36.28 → 36.60 | 514.9 → 524.2 | 10615.7 → 10671.6 | 2 → 4 | 0 → 0 | 22.84 → 22.94 | 0 → 0 |
| QEMU i686 | Window | 2 → 1 | 88.98 → 90.93 | 685.1 → 1193.8 | 10748.4 → 11257.9 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 720p60 | 1 → 1 | 88.89 → 91.82 | 303.7 → 420.0 | 10319.1 → 10471.0 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p30 | 1 → 1 | 85.78 → 91.85 | 427.9 → 748.7 | 10452.3 → 11119.3 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU i686 | 1080p60 | 1 → 1 | 87.30 → 92.05 | 457.0 → 815.2 | 10532.4 → 10872.4 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | Window | 2 → 1 | 89.30 → 90.87 | 629.3 → 1164.6 | 10687.4 → 11255.6 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 720p60 | 1 → 1 | 89.13 → 91.20 | 279.6 → 463.0 | 10337.7 → 10540.6 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p30 | 1 → 1 | 84.68 → 92.52 | 434.7 → 715.7 | 10595.4 → 10852.7 | 0 → 0 | 0 → 0 | — | 0 → 0 |
| QEMU SSE2 | 1080p60 | 1 → 1 | 87.26 → 91.71 | 474.2 → 877.4 | 10549.8 → 10931.0 | 0 → 0 | 0 → 0 | — | 0 → 0 |

### Mixer CPU %

Medians of three one-second trials. First five columns use 512-frame
periods at the indicated client count. Last two use one client with
shorter periods. Gaps sum all 21 shared-stream trials per profile.

| Guest | 1 | 2 | 4 | 8 | 16 | 256 | 128 | Gaps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 0.35 → 0.38 | 0.51 → 0.48 | 0.71 → 0.64 | 1.08 → 0.92 | 1.83 → 1.64 | 0.51 → 0.47 | 0.80 → 0.74 | 0 → 0 |
| Hyper-V SSE2 | 0.37 → 0.38 | 0.53 → 0.50 | 0.73 → 0.63 | 1.11 → 0.93 | 2.11 → 1.80 | 0.51 → 0.50 | 0.81 → 0.78 | 0 → 0 |
| VirtualBox i686 | 3.09 → 3.04 | 4.74 → 4.45 | 6.79 → 7.01 | 11.49 → 11.29 | 15.85 → 16.45 | 6.23 → 5.89 | 11.51 → 10.19 | 0 → 0 |
| VirtualBox SSE2 | 3.18 → 3.09 | 4.60 → 4.51 | 7.07 → 7.10 | 11.74 → 11.46 | 16.65 → 16.00 | 5.97 → 5.42 | 11.02 → 10.23 | 0 → 0 |
| QEMU i686 | 3.50 → 5.09 | 5.24 → 7.73 | 8.26 → 11.88 | 12.87 → 20.31 | 21.35 → 36.00 | 6.31 → 9.96 | 11.66 → 16.48 | 0 → 0 |
| QEMU SSE2 | 4.04 → 5.76 | 5.82 → 8.06 | 8.90 → 14.51 | 14.64 → 23.44 | 24.61 → 40.35 | 6.90 → 9.82 | 13.17 → 18.44 | 0 → 0 |

All 19 focused i686 and 16 SSE2 CTests passed. These included DMA,
interrupts, suspend waits, poll, signals, memory, remapping, swap,
instruction and image checks. All 22 deterministic release size
checks passed. The HDA module in each disk grew from 36,232 to
36,260 bytes. Both matched their normal build outputs and excluded
fault injection, suspend testing and timing probes. Neither the
mixer protocol nor the player’s reconnect policy changed.

## Reproduce outside CI

Use the [3R fixtures and disposable guest setup](playback-readiness.md).
Use separate configured build directories for each profile and test
variant. The fault sequence expects a fresh boot with a single HDA
controller and no other users of that controller.

```sh
cmake -S system/sys/kernel -B "$fault" -DSYLLABLE_HDA_COMMAND_TEST=ON
sh tools/benchmark-video.sh "$fault" "$samples" commands
PACING_MODE=1920x1080 sh tools/benchmark-video.sh "$fault" "$samples" pacing-vhd
```

Use `tools/benchmark-video.ps1 -Mode commands` with the disposable
VHD, a fresh output directory and the VirtualBox runner. For a
manual guest start appserver and run
`sh /boot/playback-checks.sh device commands`. Save both serial logs.
Use `SYLLABLE_HDA_TIMINGS=ON` alone for diagnostics without injection.
Use `SYLLABLE_HDA_RESUME_TEST=ON` alone for the separate resume test.
Keep all three options OFF for ordinary checks and benchmarks.
Hyper-V uses a private timed output, so it only covers the shared
software paths. No benchmark or injected failure is part of normal CI.
