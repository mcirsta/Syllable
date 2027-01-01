# Stage 3D — shared audio output and A/V sync

[MediaPlayer](mediaplayer.md) and the manual test client play local
[audio and video files](playback-formats.md) with sound. Use the
[Stage 3C controls](video-overlays.md) and M to toggle mute or +/- to
change volume by five percentage points. The wide transport bar also
accepts clicks on the level, minus and plus. The bar reports a busy or
unavailable device. Video can still play silently. An audio-only caller
gets an error if the requested output cannot open.

## Interfaces

* [AudioOutput](../system/sys/include/media/audio.h) accepts interleaved
  signed 16-bit stereo PCM. Open returns the negotiated sample rate.
  Position reports consumed and queued sample frames, underruns and a
  monotonic timestamp. One frame contains both channels. A supplied
  output belongs to the caller and must remain alive through Close.
* AudioSession plays audio without linking the GUI. Set Volume, Open a
  local path, inspect Stats, Pause or Seek in microseconds, then Close.
  Opening and seeking may block. Do those on the owner thread. WaitForEnd
  is for a non-UI caller. Rebuild clients against the new headers.
* [VideoView](../system/sys/include/media/videoview.h) handles both tracks.
  VideoOptions enables audio for paced playback by default. Set audio to
  false for silent playback. Set output to supply a different device.
  Unpaced benchmarks retain the old combined decoder. The low-level
  [Playback](playback.md) API still offers that combined stream.
* [AudioSession](../system/sys/media/playback/audio.cpp) uses the existing
  FFmpeg 9.1 source, including libswresample linked privately into the
  shared library. Mono feeds both channels. Gain and mute run in user
  space. The native reference keeps upstream assembly. The i386 shared
  resampler uses C because its assembly accesses absolute lookup tables.
  Decoder assembly and the linker's text relocation checks remain enabled.

## Timing and ownership

The video and audio readers open the same local file separately. Each
demuxer discards the unused track and each decoder has six bounded output
slots. This duplicates some file metadata and reads. It lets audio
progress even when a window stops painting or H.264 decoding stalls.
There is no unbounded packet backlog. The audio feeder sleeps on device
space. Audio workers request display priority where permitted. The
video-only decoder worker requests a lower priority. Timing on a heavily
loaded unprivileged desktop still needs checking.

Audio stays paused during initial video preparation. The feeder tracks
the output position in samples, interpolates from a monotonic observation
and caps the estimate at the last submitted sample. It inserts silence for
positive offsets and trims overlap. The window can pause the session or
stop displaying pictures independently. Seek joins the previous feeder,
flushes hardware, discards buffered data and resets conversion. The last
short block drains before EOF. When sound ends first the picture clock
continues from the last audio timestamp.

Late pictures can be discarded before conversion and again when a window
returns after a long stall. FFmpeg may skip non-reference pictures when
behind. Those do not enter the view's dropped-frame count. Count presented
frames against the known fixture length. Silent video retains the monotonic
scheduler and its overload recovery.

## Driver and mixer

The existing [HDA driver](../system/sys/kernel/drivers/audio/hda/) now
enables and verifies PCI memory access and bus mastering before DMA.
Codec responses wake the waiting thread. Do not send amplifier settings
to nodes without an amplifier. In QEMU that mistake gave a silent WAV
despite successful playback counters. The direct driver uses one writer,
a 64 KiB hardware ring and 512-frame stereo periods. It starts with three
full periods and limits normal DMA queuing to five (32–53 ms at 48 kHz).
That is a queue target. It excludes device, host and speaker delay.

The [original startup script](../system/other/init/start.sh) launched
[mediaserver](../system/sys/media/mediaserver/mediaserver.cpp) at boot.
It used per-stream shared buffers, per-stream gains, a 32-bit accumulator,
clipping and a flush thread with millisecond sleeps. It is absent from
the rebuilt image. [Stage 3E](audio-mixer.md) now supplies the default
shared output. The original Stage 3D measurements below used direct HDA.
Current hda runs exercise the new default after a direct driver check.

## Manual reproduction

These targets are outside CTest, CI and the base image. Use the two Release
builds from [Stage 3C](video-presentation.md) and a host FFmpeg with libx264.
Use a new fixture directory. Omit long for routine short checks.

```sh
samples=$HOME/video-3d-samples
sh tools/playback-samples.sh "$samples" video long
for cpu in i686 sse2
do
    build=$HOME/build-$cpu
    sh tools/benchmark-video.sh "$build" "$samples" hda
    sh tools/benchmark-video.sh "$build" "$samples" av
    sh tools/benchmark-video.sh "$build" "$samples" vhd
done
```

HDA mode stages the [PCM test](../system/sys/kernel/kernel/tests/hda_pcm.c),
attaches intel-hda and hda-duplex and records output.wav in the printed
result directory. Inspect the stereo payload as well as serial results.
Some QEMU runs left the length fields zero. The test backend in av mode
consumes frames at 48,960 per second while reporting a 48,000 Hz format.
This intentional 2% error exposes a player following wall time.
Use hda-long or av-long for the additional two-minute drift test.
For Hyper-V follow the disposable VHD instructions in the same Stage 3C
guide. In the guest start appserver, export LD_LIBRARY_PATH=/boot and run
/boot/videotest --quick, --check and --av separately. Use --av-long for
the extended run. The current Hyper-V guest has no supported sound endpoint.

## Results

Two vCPUs, 512 MiB, 640×360 window. Both builds passed shared and native
decoder tests in QEMU and player control checks on both platforms.
Pause, repeated seeks, hiding, restoring, mute and gain, mono to stereo,
44.1 to 48 kHz resampling, audio-only playback and both orders of stream
completion were exercised. The mono peaks were 4199, 2099 and 0 at full
gain, half gain and mute. QEMU HDA also accepted 44.1 kHz directly.
The PCM check forced starvation, recovered, cleared the queue and drained
48,000 frames with no further underruns. Capture measured about 750 Hz
left and 1,500 Hz right. AAC playback produced the intended 880 Hz tone.

### Baseline and silent regression check

The pre-change build was 04c78c392. The quick paced workload includes
startup and uses the same silent mode before and after. Times in ms.

| VM | Profile | 720p60, 30 frames before → after | 1080p30, 15 frames before → after |
|---|---|---:|---:|
| Hyper-V | i686 | 555 → 559 | 579 → 580 |
| Hyper-V | SSE2 | 566 → 555 | 595 → 583 |
| QEMU TCG | i686 | 1322 → 1287 | 2349 → 1733 |
| QEMU TCG | SSE2 | 1200 → 1210 | 1659 → 1846 |

Hyper-V presented all frames. QEMU presented 12 → 13 and 9 → 10 on
i686, 13 → 13 and 7 → 9 on SSE2. QEMU elapsed times include drops and
silent clock resets. Use it for correctness and overload testing.

Uncapped short runs varied substantially with startup. The longer
Hyper-V comparison used the same run function compiled against matching
old and new headers and libraries in one guest per profile. Four full
clips per resolution per invocation, old/new/new/old. Median FPS over
eight observations per build, including startup through the last Sync.

| Hyper-V | 720p60 before → after | 1080p30 before → after |
|---|---:|---:|
| i686 | 407.49 → 395.08 | 167.53 → 169.31 |
| SSE2 | 477.69 → 485.57 | 185.66 → 184.81 |

### Active audio

The original build had no device playback. These paired, two-second
runs compare silent playback to the new audio path. CPU is active time
across both guest CPUs. Skew measures the absolute difference between
the picture timestamp and the estimated consumed-sample clock at overlay
paint, before final server Sync. It excludes physical scanout and speakers.

| VM and audio | Profile | Source | Shown | CPU silent → audio | p95 skew |
|---|---|---|---:|---:|---:|
| Hyper-V timed | i686 | 720p60 | 120/120 | 15.2 → 15.3% | 1.34 ms |
| Hyper-V timed | SSE2 | 720p60 | 120/120 | 12.7 → 13.0% | 1.32 ms |
| Hyper-V timed | i686 | 1080p30 | 60/60 | 17.6 → 17.7% | 1.57 ms |
| Hyper-V timed | SSE2 | 1080p30 | 60/60 | 15.8 → 16.2% | 1.54 ms |
| QEMU HDA | i686 | 160×96 at 24 | 48/48 | 24.9 → 28.6% | 2.41 ms |
| QEMU HDA | SSE2 | 160×96 at 24 | 48/48 | 28.5 → 30.1% | 2.89 ms |

The SSE2 Hyper-V extended test showed all 2,880 frames, consumed 5,760,000
samples per channel and finished in 117.682 s at the fast device rate.
The p95 error was 1.769 ms and the last error was 1.589 ms. A wall clock
would have diverged by over two seconds.

QEMU also ran the timed checks on Pentium III and SSE2, and the HDA
checks on Pentium II with FXSR disabled. Initial i686 HDA HD tests
had 5 and 16 underruns. Scheduling the audio workers ahead of video and
allowing non-reference skips eliminated them in the repeated runs.
TCG still displayed only one to three frames per HD clip with audio on.
This is severe overload. There is no useful HD skew result for QEMU.
Check sustained HD, real device latency and recovery on hardware.

The stripped playback library grew from 2,910,096 to 3,024,900 bytes
on i686 and 3,147,664 to 3,303,428 on SSE2. The view library went from
46,860 and 50,956 to 59,196 bytes. Both were off-image at Stage 3D. HDA grew from
28,096 to 32,092 bytes. The installed driver total is 0.20% above the
[Release baseline](budgets.md), with all installed size budgets within 5%.
