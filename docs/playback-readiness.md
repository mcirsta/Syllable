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
