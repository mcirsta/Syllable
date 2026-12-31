# Stage 3B — shared playback

The [native MediaPlayer](../system/apps/media/mediaplayer/MediaPlayer.cpp)
will be the first client. Other players can use the same
[public header](../system/sys/include/media/playback.h) and
[decoder](../system/sys/media/playback/playback.cpp) without a media server,
window or sound device. This stage stops at decoded frames. It adds
nothing to the default image, boot or CTest suite.

## Consumer contract

Use one `os::Playback` per open file on a consumer thread. Serialize
`Open`, `Next`, `Seek` and `Close`. `Next` waits for a frame, EOF or an
error. Each `os::PlaybackFrame` owns its references until reuse, release
or destruction, including across seeks and closing the decoder. Keep
only a bounded number. Return codes are zero on successful open and
seek, negative on failure. `Next` returns 1 for a frame and 0 at EOF.

- H.264 delivers 8-bit planar YUV 4:2:0. Use the actual signed byte
  strides for Y, U and V. AAC delivers planar float samples, one plane
  per channel, with the sample rate and sample count per channel.
- Timestamps and durations use signed microseconds on the file timeline.
  Use presentation time within each track. Frames from different tracks
  can arrive interleaved out of time order. The player will synchronize
  them against audio progress or the monotonic clock for silent video.
- The worker feeds a reusable compressed packet directly to FFmpeg.
  It moves decoded frame references into six slots. When full, it waits
  on a condition variable. Codec reference pictures, FFmpeg packet
  buffers and frames held by the client are additional memory. The
  six-slot limit bounds queued frames, not total process memory.
- Opening uses container headers when complete. Otherwise it asks
  FFmpeg to probe streams. The default H.264 thread count is the number
  of guest CPUs up to four. Audio uses one thread. EOF drains delayed
  pictures. Seek stops the producer even with a full queue, flushes
  stale output, seeks back to a suitable packet and decodes forward.
  It discards early video and trims an overlapping audio block.
- This is local file playback. Use an ordinary file path. Video scaling,
  colour conversion, resampling, display, device output, A/V sync and
  UI work are separate [graphics follow-ups](graphics-follow-ups.md).

## Dependency and linking

[FFmpeg 9.1](https://ffmpeg.org/download.html) supplies the container,
H.264 and AAC implementations and decoder buffer pools. There is no
current equivalent on the image. A single pinned source provides
libavformat, libavcodec and libavutil. The target includes only the file
protocol, MOV/MP4 and Matroska demuxers, H.264 and AAC parsers and
decoders, with their internal dependencies. Network access, encoders,
tools, filters, scaling and resampling are disabled. The host generator
uses libx264 separately. No host encoder goes on the guest.

FFmpeg's i386 assembly uses absolute addresses even with PIC enabled.
The initial shared build produced text relocations in libavcodec and
libavutil. Turning off standalone assembly still left inline H.264 CABAC
relocations. Both final links use `-z text` to reject these. There are
two ways to build the **same API and source** for this comparison.

- `playback` builds `playback/libplayback.so.1` with private FFmpeg
  symbols, profile GCC optimizations and FFmpeg assembly disabled.
  Link the shared object by path. The test executable is `playcheck`.
- `playback_native` builds `playback/libplayback-native.a` and the
  optimized FFmpeg archives under `playback/native/sdk/lib`. Link
  the core followed by libavformat, libavcodec and libavutil into a
  fixed-address executable using the Syllable non-PIE flags. See
  [playfast](../system/sys/media/playback/build.cmake). Runtime dispatch
  intersects FFmpeg's detection with the kernel's common MMX, MMXEXT,
  SSE and SSE2 capabilities. The kernel must support XMM state before
  SSE or SSE2 is used. Neither build requires AVX.

These are alternative development artifacts. Before shipping, decide how
to share the faster implementation without duplicating codecs across
installed apps. Account for the selected binary, its source, licensing
and relinking requirements in the distribution.

## Manual reproduction

Use Arch WSL with the two current Release build trees, a built
`disk_image`, NASM, GNU make, patch and the profile toolchains. Fetch
the source into the configured `SYLLABLE_LIBS_SOURCE` directory. The
download script checks the pinned SHA-256. The port patch is applied
only to temporary copies. Host FFmpeg needs the testsrc2 and sine
sources, libx264 and the AAC encoder. Choose a new sample directory.

```sh
sh tools/fetch-playback.sh ~/toolchains
samples=$HOME/playback-samples
sh tools/playback-samples.sh "$samples" bench
for cpu in i686 sse2
do
    sh tools/benchmark-playback.sh "$HOME/build-$cpu" "$samples" bench
done
CPU_MODEL=pentium3 sh tools/benchmark-playback.sh ~/build-i686 "$samples" check
```

`check` skips the timing workloads. `vhd` prepares a disposable fixed
VHD for Hyper-V in the printed directory. Copy it to Windows and use
the Windows path in `$vhd`. The output directory must be new because
the runner replaces it.

```powershell
$name = 'syllable-playback-' + [guid]::NewGuid().ToString('N')
.\tools\hyperv-run.ps1 -Disk $vhd -Out $name -Name $name -Cpus 2 -Boot 6 -Wait 120 -PowerOff `
    -Say 'export LD_LIBRARY_PATH=/boot; /boot/playcheck && /boot/playfast && /boot/playcheck bench && /boot/playfast bench; echo timed$((42+$?))'
```

Check for four passes and `timed42` in serial1.txt. Inspect serial2.txt
for kernel failures. The short-file test deliberately triggers a
missing MP4 metadata diagnostic.

## Release results

Both CPU profiles passed on QEMU TCG and Hyper-V with two vCPUs and
512 MiB. Both implementations decoded 48 frames from MP4 and the same
48 pictures remuxed into Matroska. FNV-1a over the visible plane bytes
was `89d55c77` for both, matching a separate host decode of these
fixtures. The Matroska file was video-only.
MP4 and audio-only M4A each yielded 96,000 AAC samples per channel
at 48 kHz.
The checks cover timestamp order, B-frame draining, seeking to 1.25 s
including the first audio timestamp, rewinding, holding a frame across
close, early close, missing input and a truncated header. The i686
checks also passed with `pentium3`, `qemu32,fxsr=off` and
`pentium2,mmx=off,fxsr=off`. The latter exercised the scalar path.

The shared library occupies 2,836,384 bytes on i686 and 3,053,472 on
SSE2. The complete optimized test executable occupies 2,914,208 and
3,131,296 bytes respectively. All variants passed the ELF check for
text relocations and non-executable stacks. The extra code would exceed
the normal image size budget. It is only staged on the disposable disks.

Throughput in decoded video frames per second includes file opening,
AAC decoding and final draining. The two testsrc2 clips each last two
seconds, with 120 frames at 1280×720 and 60 at 1920×1080. The columns
below give one run per configuration, with one and two video threads.
The last two columns give elapsed time in milliseconds to the first
video frame with two threads. The shared run came first. Cache state
and host load can affect the measurements.

| VM | Build | Link | 720p ×1 | 1080p ×1 | 720p ×2 | 1080p ×2 | First 720p | First 1080p |
|---|---|---|---:|---:|---:|---:|---:|---:|
| QEMU | i686 | shared | 15.13 | 7.09 | 31.12 | 13.19 | 321.05 | 575.24 |
| QEMU | i686 | native | 18.45 | 8.09 | 36.12 | 16.08 | 309.86 | 503.86 |
| QEMU | sse2 | shared | 16.52 | 7.00 | 31.61 | 12.77 | 305.79 | 550.71 |
| QEMU | sse2 | native | 18.20 | 8.53 | 35.42 | 15.62 | 295.92 | 520.28 |
| Hyper-V | i686 | shared | 182.09 | 69.99 | 343.73 | 139.16 | 45.00 | 72.02 |
| Hyper-V | i686 | native | 257.99 | 98.98 | 489.62 | 200.60 | 39.02 | 64.01 |
| Hyper-V | sse2 | shared | 184.28 | 75.54 | 388.22 | 142.81 | 45.01 | 78.03 |
| Hyper-V | sse2 | native | 285.63 | 67.99 | 557.94 | 219.43 | 39.02 | 65.36 |

A second Hyper-V boot per profile ran four pairs, alternating which
binary ran first. Concurrent compilation on the host made the timings
much more variable. The table gives two-thread median fps and the
observed range. Compare the two links within a profile. Host load
differed substantially between boots.

| Build | Link | 720p median (range) | 1080p median (range) |
|---|---|---:|---:|
| i686 | shared | 326.7 (134.69–332.05) | 129.3 (50.40–133.49) |
| i686 | native | 453.6 (183.62–462.84) | 193.7 (113.30–195.23) |
| sse2 | shared | 149.9 (134.26–163.79) | 59.7 (45.31–80.70) |
| sse2 | native | 193.9 (180.28–298.98) | 99.5 (76.56–131.47) |

With two threads the native build led in both sets of results. In the
initial single-thread SSE2 1080p run it trailed the shared library.
These measurements include differences in code generation, linking and
cache state. They cannot isolate SIMD gains. The i686 native binary also
uses SSE2 at runtime when available. The CPU and free-page deltas in
the logs cover the whole guest, including cache activity. They give no
peak or per-process memory bound.

## Next checks

- Keep the assembly path available while resolving the i386 shared
  library issue. Check image size, peak memory and distribution terms
  before selecting the shipping configuration. Review upstream GCC
  warnings in H.264, thread naming and the variable-length code tables.
- Exercise long recordings, mixed audio and video in Matroska, multiple
  tracks, incomplete headers, missing timestamps, failed seeks, damaged
  streams and low memory. Repeat in Debug and on physical hardware.
- Expose colour metadata for conversion and scaling. Measure sustained
  frame delivery, dropped frames and A/V drift with display and audio
  output connected before drawing conclusions about player performance.
