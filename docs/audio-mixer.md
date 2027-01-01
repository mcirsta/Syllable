# Stage 3E — shared PCM playback on demand

The default for AudioSession and AudioOutput::Create() is shared playback.
A game or notification only needs [media/audio.h](../system/sys/include/media/audio.h)
and libaudio.so.1. The library links libc, libgcc and libstdc++. It has no
FFmpeg, toolkit or application server dependency. AudioSession remains
in libplayback and continues to use FFmpeg for decoding and resampling.

## Selecting an output (Stage 3I)

Call `AudioOutput::Devices(array, capacity)` when building a device list.
It returns the total number found or a negative error. Only the first
`capacity` records are filled. A null array with zero capacity counts
devices. Querying the kernel takes no writer and starts no mixer.

Call `SelectDevice(id)` before `Open`. IDs are local to this boot.
Automatic (-1) joins the active output or tries the available HDA
controllers. Explicit selection never redirects another client. Opening
a different controller while the mixer has active streams returns
`-EBUSY`. Once open, `Device()` gives the actual ID. The mixer sends
this once through the read-only status page. Push requests and PCM
buffers are unchanged. Check the returned rate even for stereo output.

An owned AudioSession retries a lost output once per open or seek.
It reopens the requested device, seeks the local file to the last
confirmed playback time and rebuilds resampling and gain state. With
automatic selection a different available controller can take over.
A borrowed output stays under its caller's control. Raw PCM producers
own any replay policy because the mixer cannot reconstruct their input.

## Using the sink

Serialize calls on each stream. Different streams can use different
threads or processes. Always check Open and use the returned sample rate.
For signed 16-bit interleaved stereo already at that rate, write sample
frames directly. For short clips call Drain before closing. A continuous
stream should feed complete periods and drain only at the end.

```cpp
#include <media/audio.h>
#include <memory>

int playMono( const int16_t *samples, int frames )
{
    std::unique_ptr<os::AudioOutput> out( os::AudioOutput::Create() );
    if( !out )
        return -ENOMEM;
    int rate = out->Open( 48000 );
    if( rate < 0 )
        return rate;
    os::PCMConverter converter( 44100, 1, rate );
    int rc = converter.Write( *out, samples, frames );
    return rc < 0 ? rc : out->Drain();
}
```

PCMConverter accepts mono or stereo at 8–96 kHz. Linear interpolation
and a carried integer phase keep the output count consistent across
writes. Use a fresh converter after a seek. Use the player's band-limited
resampler where downsampling quality matters.

## Design

1. **3E.1** separates [PCM output](../system/sys/media/audio/) from
   playback. DirectDevice() remains available for the service and tests.
   It takes the exclusive HDA writer. Applications should propagate
   device errors or offer silent playback.
2. **3E.2** lets init listen on /run/audio. A connection starts
   /usr/libexec/audiod with listener fd 3, requested nice −10, no
   supplementary groups and uid/gid 65534. The daemon refuses to run as
   root. The admin service keeps its own listener and failure counter.
   A single event loop sleeps on socket input and device deadlines.
   All paused streams leave no active DMA or periodic timer. The last
   disconnect closes HDA. Ten seconds without clients ends the process.
3. **3E.3** uses a private 16 KiB PCM ring and 4 KiB clock page per
   stream. The service grants the peer PID from SO_PEERCRED read/write
   access to PCM and read-only access to the clock. Positions use a
   sequence counter around 32-bit words. The server owns all indices,
   validates counts and acknowledges writes as the device makes space.
   The 16-stream limit bounds shared pages at 320 KiB. Socket buffers
   and private process overhead are additional.
4. **3E.4** mixes stereo S16 at 48 kHz with 44.1 kHz fallback.
   A single unity stream skips arithmetic. Otherwise the mixer sums
   samples times integer gain percentages in 32 bits, uses a wide
   intermediate for master gain and clips once. Gain(percent, mute)
   affects one stream. Pass true as the third argument for the shared
   master. Both accept 0–100. The master resets on service exit.
5. **3E.5** tracks each submitted span against the hardware cursor.
   Position counts consumed input in output-rate frames. Silence during
   starvation and final padding never advance the client's clock.
   Pause waits for submitted spans and keeps unsent samples. Resume
   continues them. Flush resets that stream and clears the device only
   for a sole client. In a mix, samples already in DMA can remain audible
   for up to three periods. Drain waits for that stream's own tail.
   A failed connection requires a new Open. The next connection after
   service exit activates a new instance.
6. **3E.6** lets the first stream call SetPeriod before Open. Later
   clients read Period() to discover the current choice. Each stream
   primes independently with three periods, including clients joining
   an active mix. Drain admits a shorter sound immediately. Normal
   backpressure limits acknowledged audio to five periods. At 48 kHz
   the three-to-five-period range is 32–53 ms at 512 frames, 16–27 ms
   at 256 and 8–13 ms at 128. Keep 512 as the default. Try 256 for
   interactive sound before paying for twice as many wakeups at 128.
   These queue lengths exclude cold activation, codec and speaker delay.

## 3E.7 — manual tests and measurements

Use disposable Release images with two vCPUs and 512 MiB. The extra
target mixer_checks and all benchmarks stay outside CTest and normal CI.
Use the [Stage 3D fixtures](playback-audio.md) in a fresh directory.

```sh
samples=$HOME/video-3e-samples
sh tools/playback-samples.sh "$samples" video
for cpu in i686 sse2
do
    build=$HOME/build-$cpu
    sh tools/benchmark-video.sh "$build" "$samples" mix
    sh tools/benchmark-video.sh "$build" "$samples" vhd
done
```

The mix mode runs direct PCM checks, mixer checks, then the HDA player
under QEMU. Inspect the stereo data in output.wav even if QEMU left
the RIFF length fields at zero. For Hyper-V boot each prepared VHD
as in [Stage 3C](video-presentation.md). In the test guest run

```sh
/usr/bin/appserver > /boot/appserver.log 2>&1 &
sleep 4
export LD_LIBRARY_PATH=/boot
/boot/mixcheck
/boot/mixcheck --video
```

Hyper-V has no supported playback endpoint. The test verifies ENODEV
from the actual service and runs the same mixer on a private listener
with a timed sink. It consumes 48,960 frames per second at a declared
48 kHz to expose clock drift. The helper is absent from production disks.
For a same-boot comparison run /boot/videotest --av before the --video
command. The earlier cff4ae305 baseline used --av on Hyper-V and --hda
on QEMU. Current --hda goes through audiod.

Checks covered gain, mute, signed saturation, stream limits, partial
requests, invalid counts, denied writable clock and executable PCM
clones, resampling, short tails, pause, independent flush, starvation,
process death and reconnect. QEMU also exercised a non-root client,
period validation, device release, ten-second idle exit, reactivation
and stable sleep counts over a 250 ms all-paused interval. Two initial
stress runs exposed gaps when one client filled all three slots before
a peer could submit its next block. Independent priming fixed that.
The final runs consumed exactly 48,000 frames per producer with zero
reported gaps. Both QEMU captures contained the opposite-sign stereo
levels and clipped sums, allowing for QEMU's 44.1 kHz conversion.

### PCM cost

Guest CPU as a percentage of both vCPUs. Each producer writes one
second of PCM. Direct and shared costs were measured on the same
build and boot. Each shared column gives the number of active streams.

| Guest | Direct | 1 | 2 | 4 | 8 | 16 |
|---|---:|---:|---:|---:|---:|---:|
| Hyper-V i686 | 0.26 | 0.36 | 0.52 | 0.66 | 0.95 | 1.63 |
| Hyper-V SSE2 | 0.26 | 0.37 | 0.50 | 0.65 | 0.97 | 1.61 |
| QEMU i686 | 1.05 | 3.22 | 5.19 | 10.93 | 12.66 | 20.81 |
| QEMU SSE2 | 0.95 | 3.58 | 5.99 | 8.88 | 14.83 | 24.50 |

| Guest | 256 CPU % | 128 CPU % | Three periods drained, 256 / 128 ms |
|---|---:|---:|---:|
| Hyper-V i686 | 0.45 | 0.67 | 15.8 / 8.0 |
| Hyper-V SSE2 | 0.47 | 0.69 | 16.0 / 8.0 |
| QEMU i686 | 5.93 | 10.08 | 14.0 / 10.0 |
| QEMU SSE2 | 6.64 | 13.17 | 14.0 / 10.0 |

The short tests time Write through Drain on an open stream. First
QEMU opens were 99 and 102 ms, subsequent joins 3.0 and 3.8 ms.
Reactivation took 98 and 138 ms in these runs. Pre-open interactive
audio outside the input handler. Hyper-V's simulated device cannot
measure hardware activation.

### A/V comparison

Each cell shows before → after with identical two-second H.264/AAC
fixtures. CPU is guest-wide. P95 is the absolute offset observed by the
player at presentation, in milliseconds. One displayed frame makes a
percentile uninformative. All outputs consumed 96,000 audio frames
without underruns.

| Guest | Clip | Shown | CPU % | Elapsed ms | P95 ms |
|---|---|---:|---:|---:|---:|
| Hyper-V i686 | sample | 48 → 48 | 1.5 → 1.7 | 1982 → 1984 | 1.82 → 1.72 |
| Hyper-V i686 | HD | 120 → 120 | 14.4 → 15.3 | 2011 → 2011 | 1.30 → 1.32 |
| Hyper-V i686 | Full HD | 60 → 60 | 17.3 → 17.6 | 2038 → 2041 | 1.46 → 1.31 |
| Hyper-V SSE2 | sample | 48 → 48 | 1.5 → 1.6 | 1981 → 1985 | 1.75 → 1.79 |
| Hyper-V SSE2 | HD | 120 → 120 | 12.4 → 12.7 | 2001 → 2010 | 1.40 → 1.36 |
| Hyper-V SSE2 | Full HD | 60 → 60 | 16.2 → 15.9 | 2036 → 2040 | 1.56 → 1.63 |
| QEMU i686 | sample | 48 → 48 | 27.7 → 31.5 | 2136 → 2140 | 2.04 → 3.01 |
| QEMU i686 | HD | 1 → 1 | 88.4 → 89.4 | 2353 → 2407 | — |
| QEMU i686 | Full HD | 1 → 1 | 87.5 → 85.8 | 3136 → 3213 | — |
| QEMU SSE2 | sample | 48 → 48 | 27.3 → 31.8 | 2125 → 2137 | 2.40 → 2.99 |
| QEMU SSE2 | HD | 2 → 1 | 87.1 → 88.4 | 2350 → 2480 | — |
| QEMU SSE2 | Full HD | 1 → 1 | 86.3 → 87.2 | 2963 → 3150 | — |

The i686 HD CPU increase from 14.4% to 15.3% warranted a same-boot
recheck. With the final binaries, switching from the direct timed sink
to the mixer on the same Hyper-V guest gave 15.0% → 14.8% for HD and
17.5% → 17.6% for Full HD on i686. SSE2 measured 12.7% → 12.9% and
15.9% → 15.9%. No video frames dropped in either pairing. The recheck
did not reproduce the larger i686 difference. For small workloads,
compare absolute CPU percentage points as well as relative changes.
QEMU's higher CPU cost and the slower SSE2 HD runs remain visible in
the original comparison.

The installed client and daemon total 48,176 bytes on i686 and 52,272
on SSE2. The release root sizes are 0.38% and 0.33% above the Stage 5
baseline. All tracked size budgets are within 5%. The video measurements
are short diagnostic runs. QEMU TCG was overloaded on both HD workloads
before and after. Keep physical end-to-end testing and the remaining
limits in [open item 203](open-items.md).
