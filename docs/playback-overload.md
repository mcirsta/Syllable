# Stage 3M — recovering from video overload

The audio reader owns the playback clock. A stalled video reader must
not move it, prevent the next playlist entry starting or make the
player seek relative to an obsolete picture. These changes are in the
shared playback libraries. No new service, worker, polling loop, picture
queue, dependency or kernel change was needed.

## 3M.1 — measuring the backlog

The manual trace records the end of the audio feeder after a successful
drain, the number of pictures decoded after that point, the number of
indexed jumps and video packets bypassed, and completion observed by the
test. Times on the `backlog` line are relative to open, except `tail_ms`
which runs from drain to observed completion. This includes shutdown and
reporting latency. A real video tail belongs in this interval too.
The existing decoder counts, presentation counts and pre-conversion
drops distinguish avoided work from a faster conversion.

## 3M.2 — recovering at a keyframe

1. Keep normal decoding while pictures meet their deadlines. With audio,
   a picture late by its full duration is dropped before conversion and
   the video reader may omit non-reference pictures.
2. At 500 ms behind, compare lag across at least 200 ms of audio progress.
   If lag is shrinking, keep decoding. If it persists or grows, publish
   the clock to the packet worker. Paused previews, explicit frame limits
   and playback after audio ends do not request new jumps.
3. For a MOV-family track with known start and duration and one index
   entry per sample, look up the preceding keyframe by decode timestamp.
   It must be within one second of the clock and save at least 250 ms of
   packet time. Require half a second of clock progress between jumps.
   Scan forward on the existing video reader, flush references at the
   actual key packet and resume there. No demuxer seek or worker restart.
   A seek resets recovery. An abandoned jump at EOF reports invalid data.
   Sparse indexes, other containers and unsuitable keyframes keep the
   non-reference policy.

A single 1.7 second stall exposed two bad choices. Jumping ahead to a
future keyframe showed 235 of 300 pictures on Hyper-V 1080p30, down from
245 and 247. Switching to the preceding keyframe helped there, but
immediately flushing a recovering decoder showed only 211 on both
VirtualBox profiles. The progress check lets a fast decoder work through
a transient stall without paying for a flush.

## 3M.3 and 3M.4 — completion and controls

The audio feeder wakes the view at completion, outside the audio lock.
A covered window can retire an expired pending picture without waiting
for an expose. A picture being painted stays protected until Sync returns.
An inactive desktop can prime audio, run a playlist and wait out a genuine
video tail. A pause still freezes playback.

After audio drain, an inactive or late reader can stop if the
selected indexed video track has already ended. A container duration
could refer to a different stream. Unknown or longer video tracks keep
decoding through EOF. Shorter video still waits for the audio tail.

`VideoStats::positionUs` keeps the displayed picture timestamp for sync
diagnostics. `playbackUs` supplies the transport position to the controls,
relative seeks and track or output changes. The overlay still reports
pending seek previews. The installed player and the shared libraries
are rebuilt together.

## 3M.5 — mixer decision

Keep the existing mixer and HDA deadlines. In the longer VirtualBox
check, each cell is median guest CPU percent over three five-second
trials at 44.1 kHz with 512-frame periods. All 24 trials reported zero
gaps. The identical manual workload ran on both revisions.

| Profile | One client | Eight clients |
| --- | ---: | ---: |
| i686 | 3.18 → 3.10 | 10.56 → 10.67 |
| SSE2 | 3.11 → 3.16 | 10.91 → 10.49 |

The earlier short SSE2 increases did not repeat here. In exploratory
VirtualBox video traces one gap had a full contribution available and
another had none after nearly 60 ms without a push. A deeper queue adds
latency for every app. No single refill or scheduling change has shown
a repeatable benefit. Audible hardware testing remains open.

## 3M.6 — before and after

Baseline `df7cca014`, 2027-01-01. Same two-vCPU 512 MiB guests and
ten-second local H.264/AAC fixtures as [3L](playback-stalls.md).
For the ordinary timing tables both CPU builds ran together, one
hypervisor at a time. Hyper-V uses the 102% timed sink. VirtualBox uses
44.1 kHz HDA with the null host backend and 1920×1080 display. QEMU TCG
uses 48 kHz HDA to WAV. These runs cannot verify audible continuity.

Each cell shows before → after. Window scales 720p60 to 640×360. Other
cases are fullscreen. Expected counts are 600 at 60 fps and 300 at
30 fps. First measures time to first picture, elapsed includes startup
and completion, and CPU covers both vCPUs. QEMU showed too few pictures
for meaningful interval percentiles.

| Guest | Case | Shown | CPU % | First ms | Elapsed ms | Interval p99 ms | Gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | Window | 600 → 600 | 13.71 → 13.40 | 69.7 → 81.0 | 9884.7 → 9896.0 | 17.11 → 17.11 | 0 → 0 |
| Hyper-V i686 | 720p60 | 600 → 600 | 26.76 → 14.58 | 29.0 → 29.0 | 9849.0 → 9844.0 | 18.65 → 17.27 | 0 → 0 |
| Hyper-V i686 | 1080p30 | 300 → 300 | 27.07 → 16.59 | 66.0 → 45.0 | 9885.0 → 9860.0 | 35.02 → 33.70 | 0 → 0 |
| Hyper-V i686 | 1080p60 | 598 → 600 | 42.28 → 31.28 | 52.0 → 54.0 | 9867.0 → 9868.0 | 20.96 → 17.62 | 0 → 0 |
| Hyper-V SSE2 | Window | 600 → 600 | 11.56 → 11.16 | 70.0 → 72.0 | 9885.8 → 9886.7 | 17.14 → 17.06 | 0 → 0 |
| Hyper-V SSE2 | 720p60 | 600 → 600 | 24.86 → 12.94 | 27.0 → 26.0 | 9842.0 → 9839.7 | 18.28 → 17.32 | 0 → 0 |
| Hyper-V SSE2 | 1080p30 | 300 → 300 | 23.52 → 15.07 | 45.0 → 44.0 | 9860.8 → 9860.1 | 34.97 → 34.08 | 0 → 0 |
| Hyper-V SSE2 | 1080p60 | 600 → 600 | 37.90 → 27.77 | 53.6 → 51.0 | 9869.4 → 9865.7 | 20.20 → 17.70 | 0 → 0 |
| VirtualBox i686 | Window | 600 → 599 | 30.92 → 28.63 | 983.1 → 953.4 | 11197.5 → 11058.6 | 22.02 → 20.96 | 1 → 1 |
| VirtualBox i686 | 720p60 | 600 → 593 | 29.68 → 27.55 | 384.5 → 304.0 | 10480.3 → 10396.1 | 21.93 → 21.90 | 0 → 0 |
| VirtualBox i686 | 1080p30 | 294 → 296 | 33.50 → 31.77 | 641.5 → 535.9 | 10756.6 → 10737.8 | 45.78 → 61.62 | 0 → 0 |
| VirtualBox i686 | 1080p60 | 588 → 589 | 43.94 → 41.19 | 555.9 → 514.1 | 10710.4 → 10650.1 | 24.30 → 25.10 | 0 → 0 |
| VirtualBox SSE2 | Window | 600 → 600 | 27.57 → 26.36 | 1021.0 → 943.1 | 11125.1 → 11044.8 | 21.88 → 21.76 | 1 → 0 |
| VirtualBox SSE2 | 720p60 | 593 → 600 | 27.05 → 26.49 | 347.7 → 376.5 | 10433.0 → 10491.2 | 22.92 → 21.94 | 0 → 1 |
| VirtualBox SSE2 | 1080p30 | 284 → 300 | 30.34 → 29.83 | 448.4 → 510.9 | 10567.3 → 10751.8 | 42.83 → 43.82 | 0 → 0 |
| VirtualBox SSE2 | 1080p60 | 583 → 581 | 37.74 → 36.68 | 463.2 → 500.8 | 10562.5 → 10602.7 | 22.96 → 23.91 | 0 → 0 |
| QEMU i686 | Window | 2 → 4 | 88.39 → 87.67 | 644.9 → 637.9 | 10719.2 → 10669.1 | — | 0 → 0 |
| QEMU i686 | 720p60 | 1 → 1 | 88.60 → 87.72 | 275.1 → 284.3 | 10301.2 → 10302.7 | — | 0 → 0 |
| QEMU i686 | 1080p30 | 1 → 1 | 80.99 → 83.14 | 424.8 → 393.8 | 12833.5 → 10495.7 | — | 0 → 0 |
| QEMU i686 | 1080p60 | 1 → 1 | 83.02 → 83.55 | 456.9 → 480.9 | 19114.4 → 10542.7 | — | 0 → 0 |
| QEMU SSE2 | Window | 3 → 12 | 88.67 → 88.18 | 628.6 → 607.9 | 10658.4 → 10637.5 | — | 0 → 0 |
| QEMU SSE2 | 720p60 | 1 → 2 | 88.11 → 88.82 | 265.6 → 267.9 | 10292.5 → 10290.5 | — | 0 → 0 |
| QEMU SSE2 | 1080p30 | 1 → 1 | 82.77 → 82.68 | 423.1 → 406.9 | 12099.1 → 10511.8 | — | 0 → 0 |
| QEMU SSE2 | 1080p60 | 1 → 1 | 83.73 → 87.62 | 454.2 → 461.0 | 18297.3 → 10513.5 | — | 0 → 0 |

### Mixer CPU %

Medians of three one-second trials. First five columns use 512-frame
periods at the indicated client count. Last two use one client with
shorter periods. Gaps sum all 21 shared-stream trials per profile.
Production mixer code and output deadlines are unchanged.

| Guest | 1 | 2 | 4 | 8 | 16 | 256 | 128 | Gaps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 0.37 → 0.36 | 0.47 → 0.48 | 0.61 → 0.62 | 0.91 → 0.90 | 1.64 → 1.60 | 0.46 → 0.46 | 0.66 → 0.66 | 0 → 0 |
| Hyper-V SSE2 | 0.37 → 0.37 | 0.49 → 0.49 | 0.64 → 0.62 | 0.96 → 0.93 | 1.60 → 1.58 | 0.46 → 0.46 | 0.68 → 0.69 | 0 → 0 |
| VirtualBox i686 | 3.59 → 3.22 | 5.38 → 4.52 | 8.38 → 7.46 | 13.03 → 11.32 | 19.20 → 16.64 | 6.38 → 6.35 | 12.31 → 11.73 | 0 → 0 |
| VirtualBox SSE2 | 3.08 → 3.56 | 4.80 → 5.33 | 7.36 → 7.30 | 11.58 → 11.07 | 16.93 → 15.32 | 6.58 → 6.68 | 13.01 → 12.94 | 0 → 0 |
| QEMU i686 | 3.37 → 3.26 | 5.11 → 4.84 | 7.75 → 7.42 | 12.54 → 12.12 | 21.10 → 20.41 | 5.80 → 5.60 | 10.41 → 10.10 | 0 → 0 |
| QEMU SSE2 | 3.65 → 3.44 | 5.79 → 5.45 | 8.78 → 8.47 | 13.95 → 13.44 | 24.00 → 22.71 | 6.16 → 6.10 | 12.18 → 11.38 | 0 → 0 |

### What changed

Hyper-V delivered every picture in both final builds. The fresh baseline
used unusually high CPU in fullscreen cases. The earlier 3L run on the
same baseline images used 31.51% and 27.96% at 1080p60, close to the new
31.28% and 27.77%. These single runs support preserving normal playback.
They do not establish a large speedup on Hyper-V.

VirtualBox delivered 589 and 581 pictures at 1080p60, within two pictures
of baseline. Both profiles used slightly less CPU. The 1080p30 picture
count rose on both builds, though the i686 99th percentile interval
increased from 45.78 to 61.62 ms. The two 720p60 fullscreen counts moved
in opposite directions by seven pictures. Two HDA device underruns were
observed before and two after. Both final gaps were at 720p, one i686
windowed and one SSE2 fullscreen. No client starvation was reported.
The one-second mixer samples vary more than the five-second trials above.

QEMU TCG 1080p60 completion fell by 44.8% on i686 and 42.5% on SSE2.
Each guest showed just one picture in this case. CPU utilization rose a
little while the work was active, especially on SSE2, but the elapsed
time nearly halved. This is a recovery result under extreme overload.
All 24 ordinary cases on each revision delivered the expected sample
count, including cases with a reported HDA gap.

### Injected decoder stall

An off-image probe sleeps for 1.7 seconds before video packet 31.
Audio stays live. These diagnostic and functional tests can overlap
other host activity. Use the ordinary timing tables for performance.
The baseline used the same injection without the recovery policy.
Packets bypassed counts only explicit indexed recovery in the new build.
The ordinary non-reference discard policy remains available throughout.

| Guest | Case | Pictures shown | Pictures decoded | Packets bypassed | Gaps |
| --- | --- | ---: | ---: | ---: | ---: |
| Hyper-V i686 | Window | 491 → 491 | 547 → 547 | 0 | 0 → 0 |
| Hyper-V i686 | 720p60 | 491 → 491 | 547 → 547 | 0 | 0 → 0 |
| Hyper-V i686 | 1080p30 | 245 → 245 | 276 → 276 | 0 | 0 → 0 |
| Hyper-V i686 | 1080p60 | 483 → 483 | 544 → 544 | 0 | 0 → 0 |
| Hyper-V SSE2 | Window | 491 → 491 | 547 → 547 | 0 | 0 → 0 |
| Hyper-V SSE2 | 720p60 | 493 → 492 | 548 → 548 | 0 | 0 → 0 |
| Hyper-V SSE2 | 1080p30 | 247 → 247 | 277 → 277 | 0 | 0 → 0 |
| Hyper-V SSE2 | 1080p60 | 487 → 487 | 546 → 546 | 0 | 0 → 0 |
| VirtualBox i686 | Window | 478 → 478 | 541 → 541 | 0 | 0 → 0 |
| VirtualBox i686 | 720p60 | 485 → 479 | 544 → 543 | 0 | 0 → 1 |
| VirtualBox i686 | 1080p30 | 234 → 230 | 273 → 272 | 0 | 0 → 1 |
| VirtualBox i686 | 1080p60 | 458 → 455 | 532 → 531 | 0 | 1 → 0 |
| VirtualBox SSE2 | Window | 477 → 480 | 540 → 542 | 0 | 0 → 0 |
| VirtualBox SSE2 | 720p60 | 487 → 482 | 546 → 544 | 0 | 0 → 0 |
| VirtualBox SSE2 | 1080p30 | 239 → 238 | 274 → 274 | 0 | 0 → 0 |
| VirtualBox SSE2 | 1080p60 | 452 → 454 | 529 → 530 | 0 | 0 → 0 |

Both fast guests worked through this transient delay. The final policy
made no jumps here, while QEMU's sustained overload did trigger jumps.
In these stall tests VirtualBox had one device underrun before and two
after. One new gap had a complete contribution ready after a 37.8 ms
interval between observations. The other had none and the last push was
59.7 ms old. Neither Hyper-V timed sink reported gaps.

### Diagnostic checks

The six separate diagnostic suites used 16 resampling sessions per QEMU
profile and 256 per Hyper-V and VirtualBox profile, 1,056 in total.
All 24 clips delivered the expected number of audio frames. No indexed
jumps occurred during normal Hyper-V or VirtualBox playback.
QEMU TCG 1080p60 made nine jumps per profile, bypassing 368 video packets
on i686 and 347 on SSE2. Both decoded one picture after audio drain and
finished 52 and 116 ms after drain respectively. The earlier prototype
could miss a drain during a blocked decoder read. It checked the lag from
the previous iteration. The view now checks the actual returned picture.

VirtualBox SSE2 recorded one HDA device underrun 693 ms into the traced
1080p30 case. The mixer reported no complete contribution ready, 512
frames previously queued (11.61 ms), an observation interval of 11.97 ms
and 35.85 ms since the last push. A 51.1 ms synchronous audio write
overlapped the observation. This narrows the investigation to startup
and the client/mixer handoff. It cannot establish when the device ran
empty or whether data was waiting on the socket.

### Checks and cost

- Both builds verified the recovered H.264 keyframe against an ordinary
  seek byte for byte on all three planes, then rewound and checked normal
  decoding. The Matroska sample exercised the fallback. Other checks
  covered pause, seeking, track changes, replacement, hidden playlist
  advancement, a real minimized window, both stream end orders, hardware
  output recovery in both HDA guests and exact sample counts.
- QEMU exercised both shared and fixed-address format decoders and the
  installed MediaPlayer twice on each build. Separate runs of the same
  decoder code checked malformed streams, transport timestamp resets,
  discontinuities and switching video while paused. The deliberately
  truncated file returned a decode error. No unexpected SIGFPE recurred.
- A repeat CTest run overlapped an image rebuild. Six fixtures could
  not copy the missing image and failed before boot. The complete rerun
  after building both images passed 15 tests on i686 and 12 on SSE2,
  including memory, swap, remapping, bitmap access, CPU state, instruction
  checks, hardware and images. An intermediate VirtualBox run overlapped
  another launch and failed during disk attachment. The last runs used
  fresh directories and passed host verification.
- Kernel size stayed at 690,404 bytes. The i686 root and ISO grew by
  12,296 and 12,288 bytes to 31,359,897 and 32,591,872. The SSE2 root
  and ISO grew by 8,200 and 8,192 bytes to 33,087,717 and 34,320,384.
  All deterministic Release size budgets passed.

### Reproduce

Follow the [3K guest procedure](playback-reliability.md#how-to-reproduce)
using short [3J fixtures](playback-pacing.md) and separate disposable
images per profile. Run `bench` for the ordinary tables. Run `short`
or `release` for diagnostics, then `overload` separately. The Windows
wrapper accepts all four modes. On a disposable guest with appserver
running, use the commands below. Substitute `timed` for `device` on
Hyper-V. Use the last command only on an HDA guest.

```sh
sh /boot/playback-checks.sh device bench
sh /boot/playback-checks.sh device short
sh /boot/playback-checks.sh device overload
/boot/mixcheck --steady
```

For baseline injection and longer mixer trials, apply only the manual
probe commit `381da9f0a` to the baseline. Run the separate `formats`
checks as described in [3L](playback-stalls.md). Finish rebuilding
images before launching disk tests. The stall injection, diagnostic
programs and performance comparisons remain outside normal CI.
