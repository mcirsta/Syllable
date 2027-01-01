# Stage 3J — audio gaps and frame delivery

The mixer can give a late producer up to one more period to send samples
or finish. Across both VirtualBox builds the three sweeps went from 21
stream gaps to zero. A same-boot check of the deadline change before
the final scan optimization went from 18 to zero. Device underruns remain during
HD playback. Keep the 512-frame default and the existing presentation
path.

## 3J.1 and 3J.2 — what happened to the samples

The shared status page now carries five per-stream counters under the
same sequence number as the playback cursor. The public audio and playback
structures grew. Rebuild the clients and service together. The Info
window shows the counters since open or flush.

- **Device underruns** count driver reports that affected this stream.
  One missed device deadline can affect several tracks.
- **Stream starvation** counts periods when another producer had data
  and this active one could not contribute a full period.
- **Empty stops** count an active output running empty without a driver
  underrun report, as on the timed test sink.
- **Primes** count starts and restarts after buffering. **Drains** count
  requests to finish outstanding samples, including short tails. Neither
  adds to the gap total. Direct HDA exposes the device counter only.

With the counters alone, VirtualBox reported 11 i686 and 4 SSE2 stream
starvations in three sweeps per profile. No device underrun accompanied
them. The mixer previously committed the next period as soon as any
client was ready and two periods remained. That could insert silence
and force a second three-period startup just before a late write or drain.

When one active producer is missing and a peer is ready, the mixer now
waits until one period remains or a socket wakes it. It checks readiness
again after handling requests. Both checks use the connected clients
already collected for the socket wait. This avoids scanning unused
client slots twice per turn. At 44.1 kHz that gives the client up to
11.6 ms. At 48 kHz it gives up to 10.7 ms. There is no new thread,
polling loop, queue space or extra startup latency for a lone stream.
If the client still cannot supply audio, the others continue.

## 3J.3 and 3J.4 — manual comparison

Reference `270b620ae` and the same timing probes on both sides, 2027-01-01.
Two vCPUs and 512 MiB per guest. The two profiles ran concurrently.
Some guest runs also overlapped between hypervisors.
Hyper-V used the private 48 kHz timed mixer at 102% speed because this
guest has no supported endpoint. VirtualBox used VBoxVGA and HDA at
44.1 kHz with the host null backend and output enabled. QEMU used TCG,
standard VGA and 48 kHz HDA to WAV. Compare within each row. Host load,
guest clock resolution and cold file reads affect short runs.

### Mixer CPU as a percentage of both guest CPUs

Medians of three one-second trials before → after. Columns 1 through 16
use 512-frame periods. The last two period sizes use one shared stream.
Gaps sum affected streams over all three sweeps.

| Guest | 1 | 2 | 4 | 8 | 16 | 256 | 128 | Gaps |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 | 0.36 → 0.36 | 0.47 → 0.47 | 0.58 → 0.63 | 0.89 → 0.91 | 1.59 → 1.57 | 0.44 → 0.46 | 0.68 → 0.65 | 0 → 0 |
| Hyper-V SSE2 | 0.37 → 0.37 | 0.49 → 0.5 | 0.62 → 0.63 | 0.93 → 0.95 | 1.56 → 1.62 | 0.48 → 0.47 | 0.71 → 0.7 | 0 → 0 |
| VirtualBox i686 | 3.8 → 3.49 | 5.25 → 5.31 | 8.03 → 7.98 | 12.37 → 11.45 | 19.47 → 16.39 | 6.84 → 6.38 | 12.64 → 12.37 | 11 → 0 |
| VirtualBox SSE2 | 3.41 → 3.24 | 5.23 → 5.05 | 7.01 → 7.67 | 9.71 → 11.11 | 15.24 → 16.06 | 6.6 → 5.85 | 12.86 → 11.79 | 10 → 0 |
| QEMU i686 | 3.06 → 3.03 | 4.95 → 4.71 | 7.66 → 7.45 | 12.39 → 12.48 | 21.03 → 20.47 | 5.57 → 5.47 | 9.73 → 9.82 | 0 → 0 |
| QEMU SSE2 | 3.56 → 3.64 | 5.67 → 5.54 | 8.6 → 8.89 | 14.71 → 13.99 | 24.7 → 23.54 | 6.34 → 6.19 | 12.38 → 11.93 | 1 → 0 |

### Rechecks and limitations

We also timed the two mixer versions in the same boot, alternating
private services and matching libraries on the same emulated device.
The initial VirtualBox comparison used three trials each with the
deadline change before narrowing the scan to connected clients.
At 16 streams the median CPU went from 16.91 to 16.36% on i686 and
17.00 to 15.73% on SSE2. Individual short tests varied in both
directions. For example, SSE2 with one stream and a 128-frame period
went from 10.91 to 13.02% there, then 12.86 to 11.79% in the main
comparison. Keep the 512-frame default.

QEMU SSE2 with four clients took 9.20 → 9.78% in five same-boot
trials when the deadline check scanned every slot. With the check
limited to the connected clients the five-trial comparison was
9.14 → 9.25%. At 16 streams the second comparison measured 21.02 →
21.62% on i686 and 25.80 → 25.76% on SSE2. One loaded i686 run
reported a device interruption affecting all 16 clients. One SSE2 run
reported an underrun with a 128-frame period. Neither was client
starvation. There is no general claim of lower CPU usage.

Running several hypervisors together also biased short CPU tests.
Hyper-V at 1080p60 measured 33.39% and 29.86% under competing load.
The tables use the repeat with Hyper-V alone and separate repeats
for QEMU mixer CPU and VirtualBox native 1080p. VirtualBox SSE2 at
the default resolution uses the complete retry below. The earlier
sweeps also completed before the video fault. QEMU TCG served
as a check of audio progress and failure handling under overload.

### Reading the video tables

The window plays 720p60 at 640×360. The remaining rows are fullscreen.
Hyper-V and QEMU reached the requested resolution. On VirtualBox the
default 1024×768 screen gives a 1024×576 picture. The separate native
runs use the matching boot resolution for each clip.

The H.264 and stereo AAC files contain 600 frames at 60 fps or 300 at
30 fps. Shown counts fresh presentations. It is the relevant measure
of frame delivery because decoder catch-up can also skip pictures before
the view counts drops. Slow counts intervals above 1.5 frame times.
Interval p99 is omitted below 100 displayed frames. A single picture
gives zero intervals and says nothing about smoothness. CPU covers
both guest CPUs during playback including startup. Gaps count audio
interruptions. All comparison clips drained exactly 480,000 or 441,000
audio frames with no output or decoder errors. An exact sample total
cannot establish uninterrupted delivery.

The log also reports first frame time, elapsed time and the maximum
observed reduction in guest free memory. This samples memory once per
second and includes the system and file cache. Each video trial is a
single observation. Use repeated tests to establish any change in
throughput.

### Window and default fullscreen

| Guest and input | Shown | CPU % | Gaps | Slow | Interval p99 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 window | 600 → 600 | 13.69 → 13.70 | 0 → 0 | 0 → 0 | 17.02 → 17.14 |
| Hyper-V i686 720p60 | 600 → 600 | 15.90 → 15.43 | 0 → 0 | 0 → 0 | 17.63 → 17.32 |
| Hyper-V i686 1080p30 | 300 → 300 | 17.73 → 17.21 | 0 → 0 | 0 → 0 | 33.97 → 34.02 |
| Hyper-V i686 1080p60 | 599 → 599 | 31.73 → 31.69 | 0 → 0 | 1 → 1 | 17.66 → 18.31 |
| Hyper-V SSE2 window | 600 → 600 | 11.64 → 11.62 | 0 → 0 | 0 → 0 | 17.04 → 17.14 |
| Hyper-V SSE2 720p60 | 600 → 600 | 14.26 → 13.94 | 0 → 0 | 0 → 0 | 17.45 → 17.65 |
| Hyper-V SSE2 1080p30 | 300 → 300 | 16.20 → 15.87 | 0 → 0 | 0 → 0 | 34.02 → 33.79 |
| Hyper-V SSE2 1080p60 | 598 → 599 | 28.51 → 28.56 | 0 → 0 | 1 → 1 | 17.64 → 18.04 |
| VirtualBox i686 window | 582 → 585 | 33.06 → 32.27 | 0 → 1 | 3 → 5 | 22.29 → 24.94 |
| VirtualBox i686 720p60 | 581 → 577 | 35.71 → 33.93 | 1 → 1 | 4 → 5 | 22.92 → 24.07 |
| VirtualBox i686 1080p30 | 242 → 255 | 43.30 → 41.78 | 1 → 0 | 4 → 4 | 268.00 → 207.25 |
| VirtualBox i686 1080p60 | 578 → 527 | 53.98 → 52.19 | 1 → 1 | 6 → 5 | 28.76 → 24.95 |
| VirtualBox SSE2 window | 590 → 598 | 29.48 → 28.92 | 0 → 0 | 3 → 1 | 21.73 → 20.94 |
| VirtualBox SSE2 720p60 | 573 → 587 | 34.92 → 34.11 | 1 → 1 | 4 → 5 | 23.90 → 24.37 |
| VirtualBox SSE2 1080p30 | 257 → 281 | 39.83 → 38.33 | 0 → 1 | 4 → 5 | 227.89 → 225.11 |
| VirtualBox SSE2 1080p60 | 549 → 555 | 49.84 → 47.31 | 1 → 1 | 5 → 4 | 23.93 → 22.94 |
| QEMU i686 window | 1 → 1 | 88.75 → 88.17 | 0 → 0 | 0 → 0 | – → – |
| QEMU i686 720p60 | 1 → 1 | 88.88 → 88.98 | 0 → 0 | 0 → 0 | – → – |
| QEMU i686 1080p30 | 1 → 1 | 82.32 → 81.56 | 0 → 0 | 0 → 0 | – → – |
| QEMU i686 1080p60 | 1 → 1 | 83.91 → 85.28 | 0 → 0 | 0 → 0 | – → – |
| QEMU SSE2 window | 4 → 1 | 89.14 → 88.61 | 0 → 0 | 1 → 0 | – → – |
| QEMU SSE2 720p60 | 1 → 1 | 89.67 → 89.15 | 0 → 0 | 0 → 0 | – → – |
| QEMU SSE2 1080p30 | 1 → 1 | 82.60 → 82.40 | 0 → 0 | 0 → 0 | – → – |
| QEMU SSE2 1080p60 | 1 → 1 | 86.49 → 85.19 | 0 → 0 | 0 → 0 | – → – |

### VirtualBox at source resolution

| Guest and input | Shown | CPU % | Gaps | Slow | Interval p99 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| VirtualBox i686 720p60 | 563 → 598 | 28.87 → 28.61 | 1 → 1 | 2 → 1 | 21.89 → 21.09 |
| VirtualBox i686 1080p30 | 240 → 268 | 43.90 → 40.60 | 2 → 3 | 5 → 4 | 248.94 → 186.13 |
| VirtualBox i686 1080p60 | 529 → 502 | 54.46 → 47.53 | 2 → 1 | 9 → 6 | 28.79 → 26.74 |
| VirtualBox SSE2 720p60 | 583 → 577 | 26.62 → 27.54 | 1 → 1 | 5 → 1 | 21.01 → 20.89 |
| VirtualBox SSE2 1080p30 | 289 → 253 | 38.43 → 40.89 | 1 → 2 | 3 → 5 | 62.85 → 214.36 |
| VirtualBox SSE2 1080p60 | 548 → 533 | 49.63 → 43.71 | 1 → 1 | 8 → 3 | 26.75 → 23.74 |

The direction of the frame change varied. Both native 1080p60
runs delivered fewer pictures after the mixer change, even where CPU
usage fell. The 1080p30 gaps between frames can exceed 200 ms. A
separate SSE2 comparison with just one VirtualBox guest at that
resolution gave 283 → 261 pictures at 30 fps and 38.92 → 40.33%
CPU. The 60 fps repeat gave 524 → 536 pictures and 43.68 → 44.73%
CPU. The 30 fps loss repeated. Investigate it alongside the audio
interruptions and long intervals in item 203.
Do not use the single-run CPU reductions as evidence of smoother playback.

### Native 1080p60 timing in milliseconds

Each cell gives p50/p95/p99 for displayed pictures. Dispatch runs from
posting to the start of drawing. Draw includes Sync. Interval measures
time between consecutive completions. Audio age is the audio clock
minus the frame timestamp at completion. Small values can round to
zero on guest clocks. These measurements end at appserver completion.
They do not measure display scanout or speaker delay. QEMU TCG was
overloaded before conversion and gave too few pictures for percentiles.

| Guest | Conversion | Dispatch | Draw | Sync | Interval | Audio age |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V i686 before | 1.52/2.00/2.28 | 0.00/0.00/0.05 | 1.53/1.70/1.79 | 1.53/1.70/1.79 | 16.24/17.39/17.66 | 2.19/2.83/3.02 |
| Hyper-V i686 after | 1.59/2.00/2.45 | 0.00/0.00/0.00 | 1.38/1.69/1.76 | 1.38/1.69/1.76 | 16.30/17.61/18.31 | 2.13/2.81/3.02 |
| Hyper-V SSE2 before | 1.55/2.00/2.15 | 0.00/0.00/0.03 | 1.45/1.70/1.78 | 1.45/1.70/1.78 | 16.27/17.43/17.64 | 2.12/2.78/3.00 |
| Hyper-V SSE2 after | 1.69/2.00/2.12 | 0.00/0.00/0.00 | 1.33/1.70/1.78 | 1.33/1.70/1.78 | 16.19/17.50/18.04 | 2.10/2.83/3.06 |
| VirtualBox i686 before | 0.99/3.15/7.04 | 0.92/3.69/6.28 | 1.84/3.89/6.56 | 1.84/3.89/6.56 | 17.79/22.82/28.79 | 2.85/12.63/16.03 |
| VirtualBox i686 after | 0.93/2.28/6.91 | 0.00/2.09/4.80 | 1.78/3.01/5.90 | 1.78/3.01/5.90 | 17.02/21.94/26.74 | 2.53/11.34/14.29 |
| VirtualBox SSE2 before | 0.93/3.13/8.05 | 0.00/2.15/4.66 | 1.80/3.77/7.96 | 1.80/3.77/7.96 | 17.67/21.86/26.75 | 2.58/12.13/14.91 |
| VirtualBox SSE2 after | 0.95/2.76/7.76 | 0.00/1.98/2.92 | 1.78/2.98/5.02 | 1.75/2.98/5.02 | 17.75/21.02/23.74 | 2.38/11.57/13.07 |

## 3J.5 — retain the two buffers

At native 1080p60 Hyper-V completed 599 and 598 pictures before the
change, then 599 and 599 on the isolated rerun. Its p95 draw
including synchronization was about 1.7 ms of a 16.67 ms frame.
The wait includes the server's copy.
It provides the completion point for safe reuse of the shared bitmap.
VirtualBox also shows long conversion and dispatch tails and occasional
HDA interruptions. The measurements do not isolate enough removable
wait to support a 10% gain or a repeatable reduction in missed pictures.
Keep the existing synchronization. Revisit with display completion
measurements on hardware before adding buffers or a server protocol.

## 3J.6 — playback checks

- The diagnostic test plays a 17-frame tail, starves one stream while a
  peer continues, restarts it, then lets the output run empty. It checks
  the event type, counts, cursor and flush reset. The timed sink exercises
  the empty-stop case. QEMU and VirtualBox exercise the driver case.
- Two MediaPlayer windows share output. The first resizes and enters
  and exits fullscreen during 720p30 playback. The other finishes two
  seconds of AAC, 96,000 or 88,200 frames. The test drives the desktop
  activation callback directly and separately minimizes and restores
  the windows. Audio must advance in the background. After restore the
  picture must advance and playback must stop cleanly.
- Both profiles passed on all three guests. The existing recovery check
  also interrupted the activated mixer during playback and while paused
  on QEMU and VirtualBox. Hyper-V uses a borrowed timed output and cannot
  validate physical device recovery.

The installed files grew by 104 bytes on each
profile. Root totals were 31,347,497 → 31,347,601 bytes on i686 and
33,075,317 → 33,075,421 on SSE2. ISOs stayed at 32,579,584 and
34,308,096 bytes. Both were within the existing budgets. During one
parallel run the SSE2 dynamic CPU test copied an incomplete system
directory while it was being rebuilt. It failed to load the boot shell.
Three isolated retries passed. Finish building before starting CTest.

### VirtualBox floating-point exception

One SSE2 run on the 1024×768 VirtualBox desktop ended in signal 8 during
the last case after completing 1080p30. The wrapper reported successful
guest shutdown but the shell returned `done178`. The two-CPU guest
reported a floating-point exception on CPU 0 with EIP `80666392` and
EBX `807eaff4`. Using the unstripped playback library's GOT at `6f2ff4`
and assuming EBX holds that GOT gives offset `56e392`, an x87 store
following a divide in `av_bessel_i0`. That function loads the GOT into
EBX and participates in the 48 to 44.1 kHz resampling path. This is
a candidate location. The trace lacks a module map and x87 status and
control words, so it cannot establish a cause.

A fresh boot of the same disk completed all four cases, the event test,
window transitions and both recovery checks. A separate scratch test
ran two concurrent AudioSession clients through 128 opens each with
a 44.1 kHz memory sink. All 256 sessions converted the two-second
48 kHz AAC sample to exactly 88,200 frames. That test omitted video
and the hardware output. Keep item 203 open.
Check guest exit markers as well as the host wrapper's exit code.

## Run manually

Use a fresh sample directory, the host FFmpeg tools and a disposable
guest. Recovery stops the guest's active mixer twice. The timing target
compiles the same VideoView source with probes into a separate program.
No probes, fixtures or benchmark programs ship in the image. No CTest
or regular CI job invokes these workloads.

```sh
samples=$HOME/video-3j-samples
sh tools/playback-samples.sh "$samples" video
sh tools/format-samples.sh "$samples"
sh tools/playback-stress-samples.sh "$samples"
sh tools/playback-pacing-samples.sh "$samples" short
for build in "$HOME/build-i686" "$HOME/build-sse2"; do
    sh tools/benchmark-video.sh "$build" "$samples" pacing
    sh tools/benchmark-video.sh "$build" "$samples" pacing-vhd
done
```

Use `release` in place of `short` in a fresh directory for 30-second
clips. The table uses 10-second clips. The QEMU command runs one sweep,
four video tests and the event, transition and recovery checks.
Use the VHD command for a separate guest disk. With appserver running,
repeat the mixer command three times for the comparison.

| Guest output | Mixer | Pacing | Other checks |
| --- | --- | --- | --- |
| HDA | `/boot/mixcheck --device` | `/boot/pacecheck` | `/boot/mixcheck --events`, `/boot/playercheck --transitions`, `/boot/playercheck --recover` |
| Timed | `/boot/mixcheck` | `/boot/mixcheck --pace` | `/boot/mixcheck --events-timed`, `/boot/mixcheck --player --transitions` |

For a fixed framebuffer run `pacing-vhd` twice, once with
`PACING_MODE=1280x720` and once with `PACING_MODE=1920x1080`. The test
copy alone requests this 32-bit boot mode. Expose both modes in the
disposable VBoxVGA guest with VirtualBox extra data `CustomVideoMode1`
set to `1920x1080x32` and `CustomVideoMode2` set to `1280x720x32`.
Check `picture` and `native=1` before quoting native numbers. A guest
with dynamic modes selects the closest available mode and restores
the old one at normal exit.
