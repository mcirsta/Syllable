# Stages 3B and 3B.1 — shared playback

The [native MediaPlayer](../system/apps/media/mediaplayer/MediaPlayer.cpp)
is the [first desktop client](mediaplayer.md). Other players can use the same
[public header](../system/sys/include/media/playback.h) and
[decoder](../system/sys/media/playback/playback.cpp) without a media server,
window or sound device. Stage 3B stops at decoded frames.
[Stage 3C](video-presentation.md) adds conversion and an optional shared
view. The desktop image now includes both shared libraries.
The performance tests remain manual.

## Consumer contract

Use one `os::Playback` per open file on a consumer thread. Serialize
`Open`, `Next`, `Seek` and `Close`. `Next` waits for a frame, EOF or an
error. Each `os::PlaybackFrame` owns its references until reuse, release
or destruction, including across seeks and closing the decoder. Keep
only a bounded number. Return codes are zero on successful open and
seek, negative on failure. `Next` returns 1 for a frame and 0 at EOF.

- Check [the frame format](playback-formats.md) before reading planes.
  Video is 8-bit or 10-bit planar YUV 4:2:0 with signed byte strides.
  Audio has one packed plane or one plane per channel. Stride is the
  byte distance to the next sample frame within a plane. Samples()
  counts frames per channel.
- Timestamps and durations use signed microseconds on the file timeline.
  Use presentation time within each track. Frames from different tracks
  can arrive interleaved out of time order. The silent view uses the
  monotonic clock.
  With audio, [playback progress](playback-audio.md) drives presentation.
- The worker feeds a reusable compressed packet directly to FFmpeg.
  VideoOnly and Presentation now queue three frame references. AudioOnly
  and Both keep six. The producer waits on a condition variable when
  full. Codec references, packet buffers and client frames use additional
  memory. Playback::Queued reports capacity, current occupancy, peak
  occupancy and damaged packets since open. Depth zero selects the
  default. The manual comparison accepts one through six slots.
- Pass an optional atomic cancellation flag through Open. Set it to stop
  probing and reading, keep it alive until Close and serialize all other
  operations. FFmpeg checks the flag cooperatively. A synchronous
  filesystem call must return before its caller can observe cancellation.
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

[FFmpeg 9.1](https://ffmpeg.org/download.html) supplies libavformat,
libavcodec, libavutil and libswresample from a single pinned source.
The [build script](../tools/build-playback-codecs.sh) enables only the
file protocol and the selected [local formats](playback-formats.md).
Network access, encoders, tools, filters and swscale are disabled.
The host generates test clips separately.

FFmpeg's i386 assembly uses absolute addresses even with PIC enabled.
The initial shared build produced text relocations in libavcodec and
libavutil. Turning off standalone assembly still left inline H.264 CABAC
relocations. Both final links use `-z text` to reject these. There are
two ways to build the **same API and source** for this comparison.

- `playback` builds `playback/libplayback.so.1` with private FFmpeg
  symbols, profile GCC optimizations and position-independent FFmpeg
  assembly since [Stage 3B.1](#stage-3b1--position-independent-assembly).
  Link the shared object by path. The test executable is `playcheck`.
- `playback_native` builds `playback/libplayback-native.a` and the
  optimized FFmpeg archives under `playback/native/sdk/lib`. Link
  the core followed by libavformat, libavcodec and libavutil into a
  fixed-address executable using the Syllable non-PIE flags. See
  [playfast](../system/sys/media/playback/build.cmake). Runtime dispatch
  intersects FFmpeg's detection with the kernel's common MMX, MMXEXT,
  SSE and SSE2 capabilities. The kernel must support XMM state before
  SSE or SSE2 is used. Neither build requires AVX.

Players should link the shared object. The fixed-address build stays a
manual performance and correctness reference. Only the shared build goes on the
[Stage 3F desktop image](mediaplayer.md).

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
    -Say 'export LD_LIBRARY_PATH=/boot; /boot/playcheck && /boot/playfast && /boot/playcheck pair && /boot/playcheck bench && /boot/playfast bench && /boot/playcheck digest && /boot/playfast digest; echo timed$((42+$?))'
```

Check for four passes, two clients, identical sets of three digest
lines and `timed42` in serial1.txt. Inspect serial2.txt
for kernel failures. The short-file test deliberately triggers a
missing MP4 metadata diagnostic.

## Stage 3B release results (before the PIC port)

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
the original image budget. See the [Stage 3F review](budgets.md) for the installed sizes.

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

## Stage 3B.1 — position-independent assembly

The unmodified optimized i386 link required 651 text relocations on
each profile. The [port patch](../tools/ffmpeg-i386-pic.patch) applies
only to the temporary copy of FFmpeg 9.1 for the shared object. The CPU
mask is common to both links. No kernel or loader change is required.

- The x86 dispatch tables leave high bit depths to FFmpeg's generic
  routines. Stage 3B.1 accepted only 8-bit 4:2:0. [Stage 3G](playback-formats.md) adds 10-bit SDR. NASM groups
  higher instruction sets in a separate section. The linker drops it
  along with unreachable 10-bit objects. The float transform table
  retains the supported SSE2 entries.
- `PIC_BASE` gets the current instruction address using a local call
  and pop. The linker resolves the distance to each constant. The
  quarter-pixel filters keep the base across the inner loop. `PIC_OP`
  saves and restores a register for isolated vector loads when all
  seven integer registers are busy. The patch also covers deblocking,
  prediction, chroma, inverse transforms, comparison and AAC helpers.
- The CABAC assembly keeps the table base in a register. The context
  pointer lives on the stack until a refill can use the temporary
  register. This keeps both the bit reader and significance loops.
- Both links retain `-z text`. The [ELF check](../tools/check-playback-elf.sh)
  also checks stack and code permissions and selected private assembly
  symbols before stripping. It rejected both original diagnostic links.
  The final libraries export the same 26 symbols as before. Each retained
  MMX, MMXEXT, SSE and SSE2 routines. Neither contains `DT_TEXTREL`.

| Release library | Before (bytes) | After (bytes) | Change |
|---|---:|---:|---:|
| i686 | 2,836,384 | 2,897,764 | +2.16% |
| SSE2 | 3,053,472 | 3,110,756 | +1.88% |

### Verification

Both links passed the original checks on QEMU TCG and Hyper-V on both
profiles. QEMU also passed on all three legacy CPU configurations above.
On Hyper-V, `digest` hashed every visible video byte and every planar
float audio byte in a separate pass. Both builds and both profiles
matched on the sample, 720p and 1080p files. Video hashes were
`89d55c77`, `8bb17298` and `d842b857` respectively. The same test tone
produced `c3177d1d` for all three. Compare the two links on the same
files since the host encoder can change the fixtures.

`playcheck pair` touches one byte of every executable library page.
It starts the second client with exec, after the first has received a
frame. Both must drain all 48 frames and 96,000 samples per channel.
On Hyper-V the initial verification boots saw free-page counts fall by
649 then 1 for i686 and 730 then 1 for SSE2 when touching 522 and 572
code pages respectively. File caching also consumes memory. The small
second delta is evidence of sharing. It cannot measure private RSS or
identify the physical page behind each mapping.

### Manual performance comparison

The original shared library came from commit `2b5408e06`. For matched
runs, stage that profile's original `libplayback.so.1` in `/lib` on a
copy of the prepared test disk, keeping the new one at its root. Use
`LD_LIBRARY_PATH=/boot/lib /boot/playcheck bench` for A, the same
client with `LD_LIBRARY_PATH=/boot` for B and `/boot/playfast bench`
for C. Run `pair` under each library path first. The different text
page counts confirm that both versions loaded.

The two Hyper-V boots per profile each used all six orders of A/B/C.
QEMU used ABC then CBA on the first boot and the reverse order on the
second. The medians below use 12 runs per configuration on Hyper-V and
four on QEMU. The preliminary separate boots are excluded. Both VMs
had two vCPUs and 512 MiB. Concurrent host builds and guest tests varied
during the measurements. Read small differences cautiously.

Throughput includes opening, reading, audio decoding and draining.
The last column compares milliseconds from open to first picture.
The target was 95% of the static decoder's throughput.

| VM | Profile | Threads | Clip | Before fps | Shared fps | Static fps | Gain | % of static | First ms |
|---|---|---:|---|---:|---:|---:|---:|---:|---:|
| QEMU | i686 | 1 | 720p | 13.68 | 14.42 | 15.69 | +5.4% | 91.9% | 1169.2 → 1176.5 |
| QEMU | i686 | 1 | 1080p | 5.64 | 5.92 | 6.79 | +4.8% | 87.0% | 857.3 → 849.2 |
| QEMU | i686 | 2 | 720p | 26.75 | 27.49 | 30.03 | +2.8% | 91.5% | 435.9 → 380.3 |
| QEMU | i686 | 2 | 1080p | 11.37 | 12.53 | 13.25 | +10.2% | 94.5% | 626.5 → 588.3 |
| QEMU | sse2 | 1 | 720p | 14.01 | 15.14 | 15.75 | +8.1% | 96.1% | 1169.7 → 1087.1 |
| QEMU | sse2 | 1 | 1080p | 5.71 | 6.88 | 6.55 | +20.4% | 105.0% | 962.1 → 768.3 |
| QEMU | sse2 | 2 | 720p | 26.92 | 29.07 | 30.80 | +8.0% | 94.4% | 361.0 → 374.5 |
| QEMU | sse2 | 2 | 1080p | 10.93 | 12.83 | 13.38 | +17.4% | 95.9% | 606.8 → 608.8 |
| Hyper-V | i686 | 1 | 720p | 167.25 | 227.36 | 231.37 | +35.9% | 98.3% | 85.3 → 81.2 |
| Hyper-V | i686 | 1 | 1080p | 63.07 | 86.05 | 88.34 | +36.4% | 97.4% | 134.6 → 130.1 |
| Hyper-V | i686 | 2 | 720p | 321.11 | 391.73 | 433.74 | +22.0% | 90.3% | 47.0 → 46.5 |
| Hyper-V | i686 | 2 | 1080p | 119.13 | 169.63 | 184.28 | +42.4% | 92.1% | 80.6 → 71.5 |
| Hyper-V | sse2 | 1 | 720p | 193.75 | 262.45 | 261.90 | +35.5% | 100.2% | 81.0 → 75.7 |
| Hyper-V | sse2 | 1 | 1080p | 70.59 | 95.66 | 102.03 | +35.5% | 93.8% | 131.7 → 124.6 |
| Hyper-V | sse2 | 2 | 720p | 362.88 | 491.49 | 503.93 | +35.4% | 97.5% | 47.0 → 42.9 |
| Hyper-V | sse2 | 2 | 1080p | 132.22 | 201.69 | 195.66 | +52.5% | 103.1% | 77.5 → 68.5 |

All 16 throughput medians improved over the earlier shared build.
With two threads the SSE2 library reached 97.5% and 103.1% of static
on Hyper-V. The i686 results were 90.3% and 92.1%. The 720p i686
shortfall persisted across both boots. Single-thread SSE2 1080p also
fell below 95% on both Hyper-V boots. QEMU varied substantially between
boots and stayed below real-time rates for these clips. Values above
100% do not establish that shared code is intrinsically faster. Repeat
on an idle host before targeting the remaining gap. These tests stop
at decoded samples and frames, before device output or A/V sync.

## Next checks

- Check image size, peak memory and distribution terms before shipping.
  Recheck the port against each FFmpeg update, including unusual H.264
  macroblock modes and HE-AAC SBR and PS streams. Review upstream GCC
  warnings in H.264, thread naming and the variable-length code tables.
- Exercise long recordings, mixed audio and video in Matroska, multiple
  tracks, incomplete headers, missing timestamps, failed seeks, damaged
  streams and low memory. Repeat in Debug and on physical hardware.
- Expose colour metadata for conversion and scaling. Measure sustained
  frame delivery, dropped frames and A/V drift with display and audio
  output connected before drawing conclusions about player performance.
