# Stage 3G — local media formats

[MediaPlayer](mediaplayer.md) and other [playback clients](playback.md)
use the same installed library. Codec support adds no service, host
encoder, second decoder library or per-player copy. FFmpeg 9.1 remains
pinned. The build enables local file input only. The owner accepted
the [one-time increase in image size](budgets.md) for both profiles.
AV1 is deferred.

## 3G.1 — audio

The decoder accepts mono or stereo AAC, MP3, MP2, FLAC, Vorbis, Opus
and uncompressed WAV (unsigned 8-bit, signed little-endian 16, 24 or
32-bit, and 32-bit little-endian float). FFmpeg expands 24-bit samples
into 32-bit words. Inspect PlaybackFrame::GetFormat() and Stride() before
reading. Packed data uses plane zero. Planar data has a plane per channel.

At the sink rate, interleaved stereo S16 goes straight to the [audio
output](playback-audio.md). Local gain, if needed, uses a bounded scratch
buffer so clients retain immutable source samples. Other formats use
libswresample. Mono duplicates at unity gain. The format, channel count
and rate must stay constant. The supported input range is 8–192 kHz.

MP3, Opus and Vorbis seek up to 150 ms early. Decoder delay and padding
come from FFmpeg. The reader trims overlapping samples in the actual
plane layout. The mixer uses its usual output clock and starts on demand.

## 3G.2 — video and containers

Alongside H.264, the library decodes MPEG-1, MPEG-2, MPEG-4 Part 2,
VP8, VP9 and HEVC in software. The demuxers cover MOV/MP4, Matroska
including WebM, AVI, MPEG program and transport streams, WAV, FLAC,
MPEG audio and Ogg. MPEG video probing also disambiguates program
streams. Some files with these extensions use unsupported codecs.

Headers with complete stream configuration keep the fast open path.
For MPEG program and transport streams the reader seeks up to two
seconds early, waits for a video keyframe and discards preroll. A PES
boundary may split MPEG audio. Only at seek startup, before a successful
feed, allow up to eight invalid MP2/MP3 packets to resynchronize. FFmpeg
can log a missing header at that boundary. After a stream has
started, Stage 3H also counts isolated damaged packets and can continue
when clean packets resume. More than eight consecutive bad packets,
unresolved damage at EOF and I/O errors terminate playback. MPEG clock
restarts over a second backwards and jumps beyond the 60-second audio
gap limit start a new span on each track. Smaller forward gaps remain
on the timeline.

## 3G.3 — presentation and CPU paths

VideoPicture uses signed byte strides and defaults to 8 bits per sample.
For planar 10-bit little-endian 4:2:0 SDR, each sample occupies the low
ten bits of a word. The [converter](video-presentation.md) scales and
rounds into reusable rows. It avoids a second full-frame surface. The
native-size path uses SSE2 when available, with a scalar tail. Existing
8-bit MMX, SSE2 and scalar paths remain. Output is RGB32 or RGB565.
Only BT.601 and BT.709 matrices and the existing unspecified-matrix
fallback are supported. PQ and HLG transfer tags are rejected.

The [i386 changes](../tools/ffmpeg-codecs-pic.patch) retain runtime
dispatch for MPEG audio transforms, Vorbis, FLAC, 8-bit VP9 motion
compensation, HEVC residual addition (8 and 10 bits) and 8-bit HEVC
band filtering. Stage 3H restores MPEG half-pixel and simple inverse
transform paths, VP8 filtering and transforms, and VP9 8-bit transforms
and loop filters. The i386 build reserves a PC base in routines with a
spare register. VP9 intra prediction, some MPEG-4 paths and parts of
HEVC still use portable implementations in the shared build. The manual
fixed-address reference retains upstream assembly for comparison.
Both links reject text relocations. The installed library is checked
for retained functions, instruction guards and executable permissions.

## 3G.4 — desktop and manual verification

The registrar and MediaPlayer agree on the following file associations.

| Family | Extensions |
| --- | --- |
| MPEG audio, FLAC and WAV | mp3, mp2, flac, wav |
| Ogg and Matroska audio | ogg, oga, opus, mka |
| Movie and MPEG-4 audio | mov, mp4, m4v, m4a |
| Matroska, WebM and AVI | mkv, webm, avi |
| MPEG streams | mpg, mpeg, ts, mts, m2ts |

Use the [normal Release builds](cpu-builds.md) with the player enabled.
The host FFmpeg needs libx264, libx265 with 10-bit support, libvpx,
libmp3lame, libvorbis and libopus. Use a new sample directory. All clips
are synthetic. The test executables and fixtures stay off the shipped
image. No benchmark or timing assertion runs in normal CI.

```sh
samples=$HOME/video-3g-samples
sh tools/playback-samples.sh "$samples" video
sh tools/format-samples.sh "$samples"
for cpu in i686 sse2
do
    build=$HOME/build-$cpu
    sh tools/benchmark-video.sh "$build" "$samples" formats
    sh tools/benchmark-video.sh "$build" "$samples" formats-vhd
done
```

The first mode exercises QEMU HDA and records output.wav. The second
prepares a disposable Hyper-V disk. Boot with two virtual CPUs and run

```sh
/usr/bin/appserver > /boot/appserver.log 2>&1 &
sleep 4
/boot/pixels && /boot/formats && /boot/formatfast
/boot/mixcheck --player
```

The two format executables run 17 fixtures through the installed DSO
and the reference respectively. They check audio length, amplitude,
mono duplication, playback after EOF and seek, and video depth, count,
timestamps and conversion. The two MPEG streams run six seconds with
a seek to 3.760 s. Other clips run two seconds with a seek to 0.750 s.
The player adds three 720p30 clips and exercises the real window,
controls, playlist, multiple streams and two simultaneous audio clients.

## Results

Both Release profiles passed the format checks on QEMU and Hyper-V.
QEMU also ran the shared checks on a Pentium II model and with MMX
and FXSR disabled. The i686 desktop launched MediaPlayer from FileBrowser
for MP3 and WebM. The Dock, application view and folder checks passed.
Image and user instruction checks passed on both Release profiles and
the SSE2 diagnostic build. Kernel instruction, hello and memory tests
passed on both Release profiles. The Stage 3G measurements used musl's
allocate-and-copy fallback. The kernel subsequently gained
[private memory resizing](mremap.md).

Standalone audio yielded 96,000 output frames each. S16 WAV and FLAC
gave matching PCM digests. Both MPEG clips produced 150 pictures and
288,000 audio frames. The first picture after the late seek was at
3.770022 s with 107,520 audio frames remaining. VP8, VP9, HEVC and
Main 10 gave identical picture digests between builds and VMs.
For MPEG-1, MPEG-2 and Part 2 the digests differed. A separate i686
QEMU comparison of every converted RGB channel across all 350 pictures
found a maximum difference of 2/255 and mean absolute differences at
most 0.00005 channel levels, consistent with inverse transform rounding.

### Manual player benchmarks

Each cell shows the median of three runs. The arrow separates Stage 3F
(commit 2bc7b3ce0) from Stage 3G. New codecs have no playable baseline.
The window has a 640×360 picture area. Two virtual CPUs play two-second
clips with audio. VP9 uses Opus and the other timed clips use AAC.
The new clips are 1280×720 at 30 fps. CPU is active time across the
guest divided by elapsed time and CPU count. Memory is the decrease
in free guest pages at 800 ms in KiB. It includes caches and depends on
decoder progress. It does not measure peak usage or process RSS.

Hyper-V used a private mixer with a timed output because the guest
has no supported sound endpoint. QEMU used emulated HDA and the default
mixer. All timed player runs reported 96,000 frames played and zero
underruns. Real speaker latency and sustained playback remain untested.

| Guest | Build | Clip | Shown | CPU % | Elapsed ms | First ms | Memory KiB |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| Hyper-V | i686 | H.264 160×96 | 48 → 48 | 1.8 → 1.6 | 1985.0 → 1984.0 | 15.2 → 15.0 | 3108 → 3100 |
| Hyper-V | i686 | H.264 720p60 | 120 → 120 | 15.8 → 15.2 | 2021.0 → 2018.0 | 48.0 → 44.6 | 24524 → 24520 |
| Hyper-V | i686 | H.264 1080p30 | 60 → 60 | 18.6 → 17.8 | 2045.8 → 2041.0 | 69.9 → 68.0 | 47296 → 47288 |
| Hyper-V | i686 | VP9 | 60 | 12.1 | 1999.5 | 29.9 | 17600 |
| Hyper-V | i686 | HEVC | 60 | 13.5 | 2023.0 | 52.0 | 23808 |
| Hyper-V | i686 | HEVC Main 10 | 60 | 19.0 | 2041.0 | 69.0 | 39096 |
| Hyper-V | sse2 | H.264 160×96 | 48 → 48 | 1.6 → 1.7 | 1985.1 → 1984.1 | 15.3 → 15.0 | 3120 → 3100 |
| Hyper-V | sse2 | H.264 720p60 | 120 → 120 | 13.0 → 12.9 | 2020.2 → 2015.3 | 49.0 → 44.0 | 24524 → 24528 |
| Hyper-V | sse2 | H.264 1080p30 | 60 → 60 | 16.2 → 16.2 | 2040.2 → 2039.6 | 66.0 → 67.0 | 47300 → 47300 |
| Hyper-V | sse2 | VP9 | 60 | 11.8 | 1999.2 | 30.0 | 17684 |
| Hyper-V | sse2 | HEVC | 60 | 12.7 | 2023.1 | 51.9 | 23920 |
| Hyper-V | sse2 | HEVC Main 10 | 60 | 20.6 | 2036.2 | 64.0 | 39220 |
| QEMU | i686 | H.264 160×96 | 48 → 48 | 32.0 → 30.6 | 2158.8 → 2156.7 | 143.3 → 144.8 | 3164 → 3272 |
| QEMU | i686 | H.264 720p60 | 1 → 1 | 89.1 → 89.0 | 2553.3 → 2453.1 | 336.9 → 344.9 | 17380 → 16564 |
| QEMU | i686 | H.264 1080p30 | 1 → 1 | 86.6 → 88.4 | 3256.6 → 3186.3 | 504.3 → 501.9 | 29324 → 29300 |
| QEMU | i686 | VP9 | 1 | 96.6 | 2778.6 | 312.9 | 8672 |
| QEMU | i686 | HEVC | 1 | 79.7 | 2837.4 | 631.9 | 16516 |
| QEMU | i686 | HEVC Main 10 | 1 | 79.1 | 3078.4 | 624.9 | 20380 |
| QEMU | sse2 | H.264 160×96 | 48 → 48 | 31.5 → 30.3 | 2157.3 → 2148.2 | 143.0 → 132.0 | 3296 → 3176 |
| QEMU | sse2 | H.264 720p60 | 1 → 1 | 88.3 → 89.0 | 2725.6 → 2451.3 | 347.3 → 337.0 | 17444 → 17436 |
| QEMU | sse2 | H.264 1080p30 | 1 → 1 | 86.0 → 86.8 | 3335.2 → 3120.4 | 556.2 → 501.9 | 25816 → 29188 |
| QEMU | sse2 | VP9 | 1 | 95.9 | 2883.6 | 365.0 | 8740 |
| QEMU | sse2 | HEVC | 1 | 78.3 | 3066.1 | 641.7 | 14184 |
| QEMU | sse2 | HEVC Main 10 | 1 | 77.6 | 3501.3 | 737.9 | 21536 |

Hyper-V displayed every picture with zero drops. H.264 playback costs
remained close to the previous build. Main 10 was the most expensive
new path. The short clips do not establish an advantage for either
CPU profile. QEMU TCG displayed every picture at 160×96 and only the
first picture at HD resolutions. The SSE2 QEMU 1080p memory snapshot
rose by 3,372 KiB while elapsed time fell. Hyper-V remained at 47,300
KiB. Check memory at matched decode progress on physical hardware.

For a separate indication of the cost of the portable paths, one
Hyper-V pass of the 320×180 fixtures on i686 took 45 ms for MPEG-2
and 27 ms for VP8 in the shared build, against 30 ms and 18 ms in the
fixed-address reference. This includes opening, decoding, conversion
to 160×90 and hashing. These are historical Stage 3G results. See
[Stage 3H performance](playback-performance.md) for longer measurements
and [item 159](open-items.md) for remaining work.
