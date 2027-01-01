# Stage 3H playback and performance

Baseline 4db6466fc and Stage 3H used the same kernel with private
mapping resize enabled. Release i686 and SSE2 ran on two virtual CPUs
and 512 MiB. The output window has a 640×360 picture area. All media
is synthetic. All benchmarks and test programs here are manual. None
run in normal CI or ship on the image.

## 3H.1 — queue capacity and memory

The test decodes the same H.264 frames at each depth, pauses consumption
for 600 ms after frame 30 and samples system free pages after every
frame. The first six-slot run warms file data. At frame 30 every queue
in the following comparison had reached its limit. Peak KiB include
codec buffers, system activity and cache. The last column is the largest
absolute change from the starting value after releasing the frame and
closing the decoder, across the four warm runs.

| VM | Build | Clip | 2 slots | 3 | 4 | 6 | After close |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| Hyper-V | i686 | 720p60 | 17536 | 17548 | 18916 | 21700 | 36 |
| Hyper-V | i686 | 1080p30 | 33792 | 36916 | 39920 | 45992 | 136 |
| Hyper-V | sse2 | 720p60 | 17536 | 17544 | 18916 | 21696 | 32 |
| Hyper-V | sse2 | 1080p30 | 33824 | 36884 | 39932 | 45996 | 88 |
| QEMU | i686 | 720p60 | 17540 | 17552 | 18920 | 21700 | 32 |
| QEMU | i686 | 1080p30 | 33792 | 36912 | 39912 | 45984 | 140 |
| QEMU | sse2 | 720p60 | 17528 | 17548 | 18912 | 21684 | 32 |
| QEMU | sse2 | 1080p30 | 33792 | 36872 | 39900 | 46064 | 68 |

Three slots keep one frame of headroom over the shallowest trial.
They save about 4 MiB at 720p and 9 MiB at 1080p. There was no HD
frame loss on Hyper-V with this fixed limit. We kept six slots for
audio and combined consumers. There is no adaptive sizing, extra
copy or background sampler in the library.

A separate QEMU i686 run counted entries at the linked kernel's
sys_linux_mremap symbol with a host translation plugin. There were
22 by the end of the format suite and still 22 after playercheck.
These player workloads did not exercise the resize fast path.
The [allocator results](mremap.md) should not be extrapolated to playback.

## 3H.2 and 3H.3 — controls and local recordings

Paused seeks coalesce for up to 15 ms. Playing seeks run immediately.
Presentation accepts one preview even when paused, holds the audio
clock and then sleeps. Replacement cancels both FFmpeg readers.
MediaPlayer waits for the stopped notification before completing
window shutdown. Direct Close remains synchronous to protect borrowed
outputs. Use regular files. An interrupt callback cannot preempt
a blocked filesystem or output call.

Manual checks included a 20-seek burst, hidden views, paused audio
and video track switches, replacement during open, a cancelled reader,
repeated shutdown, attached artwork, two video streams, a default
5.1 track with stereo fallback, long UTF-8 labels and control characters.
The installed registrar returned MediaPlayer for all 20 extensions
on both QEMU builds. This tests the association lookup. It does not
simulate a double-click for every extension.

The [format checks](playback-formats.md) also covered variable frame
intervals, seeking back and forth up to 298 seconds, a one-second
transport gap with silence, concatenated TS recordings restarting
their clocks, an isolated bad H.264 packet and a truncated MP4.
Both QEMU builds read the index of a 2,147,546,600-byte MP4 on an
ISO and sought to 1 s. The large fixture inserts a free box before
the index. Its media payload is small.

## 3H.4 — codec measurements

Milliseconds per 250 frames at 640×360, including open and a sampled
luma digest. Two decoder threads. The shared and fixed-address reference
were run together on each guest. Hyper-V uses the median of three pairs.
QEMU TCG uses one pair for diagnostics. Arrows run from baseline to
Stage 3H. Each comparison matched frame counts and sampled digests.

| VM | Build | Codec | Shared ms | Reference ms |
| --- | --- | --- | ---: | ---: |
| Hyper-V | i686 | MPEG-2 | 227 → 216 | 200 → 195 |
| Hyper-V | i686 | VP8 | 300 → 170 | 146 → 165 |
| Hyper-V | i686 | VP9 | 365 → 264 | 240 → 251 |
| Hyper-V | i686 | Main 10 | 495 → 517 | 434 → 471 |
| Hyper-V | sse2 | MPEG-2 | 221 → 195 | 184 → 182 |
| Hyper-V | sse2 | VP8 | 293 → 146 | 142 → 147 |
| Hyper-V | sse2 | VP9 | 367 → 241 | 238 → 237 |
| Hyper-V | sse2 | Main 10 | 481 → 493 | 445 → 460 |
| QEMU | i686 | MPEG-2 | 1786 → 1962 | 2154 → 2162 |
| QEMU | i686 | VP8 | 3353 → 1920 | 1835 → 1771 |
| QEMU | i686 | VP9 | 3512 → 3038 | 3069 → 3186 |
| QEMU | i686 | Main 10 | 6562 → 5308 | 5507 → 5989 |
| QEMU | sse2 | MPEG-2 | 1757 → 1923 | 1996 → 1895 |
| QEMU | sse2 | VP8 | 2921 → 1866 | 1789 → 1716 |
| QEMU | sse2 | VP9 | 3709 → 2991 | 3141 → 3317 |
| QEMU | sse2 | Main 10 | 7490 → 6496 | 6768 → 7155 |

VP8 and VP9 showed the largest reproducible gaps. MPEG-2 improved
on Hyper-V, particularly SSE2, and slowed in QEMU TCG. The MPEG
inverse transform changes rounding to match the reference on these
fixtures. The Main 10 gap did not consistently exceed 10% across both
Hyper-V builds. We left its assembly unchanged. Further work needs
physical CPU measurements. No new instruction set or dependency is
required. The i686 shared suite also passed on QEMU Pentium II with
and without MMX and FXSR.

## 3H.5 — player measurements

CPU is active guest time as a percentage of both CPUs together.
Hyper-V has no usable sound device in this configuration and uses the
shared mixer with its 2% fast timed endpoint. QEMU uses emulated HDA
with a WAV sink. Results do not measure acoustic delay. The VMs shared
the build host during some runs. In particular the five-minute QEMU
baseline overlapped compilation. Compare that run as a stress check.

### Sustained playback

30 seconds at 1280×720 and 300 seconds at 320×180, both H.264 at
30 fps. A manual observer sampled every 50 ms. Age is the audio
clock minus the last painted timestamp. Each pair is the mean in
seconds 3–8 and the five seconds ending one second before EOF, in ms.
It includes normal frame hold. Worst is maximum absolute sampled age.
Peak is the drop in system free KiB including file cache. Decoder
catch-up can skip non-reference frames before presentation, so shown
plus dropped can be less than the source count.

| VM | Build | s | Shown | Dropped | CPU % | First ms | Peak KiB | Age early,late | Worst ms | Underruns |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V | i686 | 30 | 900 → 900 | 0 → 0 | 8.7 → 10.0 | 72.8 → 65.0 | 35648 → 31336 | 17.7,17.9 → 16.9,17.8 | 34.7 → 35.0 | 0 → 0 |
| Hyper-V | i686 | 300 | 9000 → 9000 | 0 → 0 | 2.4 → 2.2 | 393.5 → 118.1 | 25244 → 24944 | 17.8,18.0 → 17.3,17.3 | 34.7 → 35.2 | 0 → 0 |
| Hyper-V | sse2 | 30 | 900 → 900 | 0 → 0 | 7.4 → 7.3 | 73.9 → 69.0 | 35788 → 31396 | 18.2,18.0 → 17.7,17.6 | 34.8 → 34.9 | 0 → 0 |
| Hyper-V | sse2 | 300 | 9000 → 9000 | 0 → 0 | 2.2 → 2.1 | 129.3 → 118.3 | 25376 → 25132 | 17.6,17.2 → 18.2,17.4 | 34.9 → 35.1 | 0 → 0 |
| QEMU | i686 | 30 | 117 → 96 | 522 → 521 | 93.0 → 91.5 | 1070.1 → 1388.5 | 30432 → 29324 | 268.9,1785.0 → 545.4,195.0 | 6290.4 → 2852.6 | 0 → 0 |
| QEMU | i686 | 300 | 8564 → 8986 | 261 → 14 | 56.1 → 47.0 | 2961.6 → 1047.7 | 25580 → 25520 | 397.7,19.7 → 19.6,20.4 | 1906.6 → 170.8 | 34 → 2 |
| QEMU | sse2 | 30 | 167 → 108 | 491 → 524 | 93.0 → 92.0 | 953.0 → 1114.6 | 30580 → 29372 | 128.7,344.2 → 598.7,234.7 | 5739.3 → 3632.5 | 0 → 0 |
| QEMU | sse2 | 300 | 8572 → 8990 | 273 → 10 | 55.8 → 46.9 | 2409.4 → 1094.0 | 25856 → 25576 | 42.1,20.5 → 18.8,19.7 | 1689.6 → 196.7 | 8 → 1 |

Every run drained all 1,440,000 or 14,400,000 audio frames. Hyper-V
showed no accumulating drift. In the five-minute runs the system
free-page change grew with the 14 MB file. Use the warm close tests
below to distinguish persistent growth. A second 30-second test in
the same guest with both versions measured CPU of 9.3 → 9.1% i686
and 7.9 → 7.9% SSE2. Both showed all 900 frames without underruns.
QEMU TCG remains overloaded at HD. It showed fewer frames on the
30-second run and had occasional audio underruns on the longer one.

### Open, play, seek, switch and close

100 cycles per run on the actual player window. Seek time runs from
request to the first observed displayed position at or beyond 900 ms,
with 10 ms observation intervals. The last two columns compare system
memory after close at cycles 1 and 100. Cache growth is part of the
free-page change. Small signed changes include other guest processes.

| VM | Build | Mean seek ms | Max ms | Free KiB consumed | Cache KiB added |
| --- | --- | ---: | ---: | ---: | ---: |
| Hyper-V | i686 | 36.9 → 37.8 | 43.0 → 43.0 | 256 → 192 | 0 → 0 |
| Hyper-V | sse2 | 44.7 → 34.6 | 62.1 → 51.0 | 248 → 220 | 0 → 0 |
| QEMU | i686 | 203.7 → 178.4 | 355.9 → 233.4 | 348 → 156 | 256 → 256 |
| QEMU | sse2 | 201.6 → 180.4 | 353.6 → 382.0 | 288 → 144 | 256 → 256 |

### Short player runs

Medians of three runs per build. The first three clips use H.264.
VP9, HEVC and Main 10 use 720p30. Each clip lasts two seconds.
All drained 96,000 audio frames without underruns. Memory is the
historical system free-page sample at 800 ms for comparison with
Stage 3G. Use the matched queue test above for memory decisions.

| VM | Build | Clip | Shown | Dropped | CPU % | Elapsed ms | First ms | KiB at 800 ms |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Hyper-V | i686 | H.264 160×96 | 48 → 48 | 0 → 0 | 2.1 → 2.1 | 1988.1 → 1988.2 | 18.0 → 17.5 | 3100 → 3052 |
| Hyper-V | i686 | H.264 720p60 | 120 → 120 | 0 → 0 | 17.0 → 16.1 | 2024.3 → 2022.3 | 52.0 → 50.0 | 24528 → 20344 |
| Hyper-V | i686 | H.264 1080p30 | 60 → 60 | 0 → 0 | 19.4 → 17.7 | 2048.2 → 2041.8 | 74.0 → 68.0 | 47296 → 38100 |
| Hyper-V | i686 | VP9 | 60 → 60 | 0 → 0 | 13.7 → 8.8 | 2002.2 → 1997.5 | 31.0 → 27.7 | 17608 → 13472 |
| Hyper-V | i686 | HEVC | 60 → 60 | 0 → 0 | 15.7 → 14.4 | 2033.3 → 2022.8 | 58.0 → 50.0 | 23816 → 21032 |
| Hyper-V | i686 | HEVC Main 10 | 60 → 60 | 0 → 0 | 22.6 → 19.7 | 2046.3 → 2040.9 | 73.0 → 68.0 | 39100 → 33524 |
| Hyper-V | sse2 | H.264 160×96 | 48 → 48 | 0 → 0 | 1.9 → 2.2 | 1985.9 → 1987.6 | 15.9 → 16.1 | 3100 → 3052 |
| Hyper-V | sse2 | H.264 720p60 | 120 → 120 | 0 → 0 | 15.2 → 16.8 | 2021.0 → 2021.7 | 47.0 → 47.2 | 24528 → 20356 |
| Hyper-V | sse2 | H.264 1080p30 | 60 → 60 | 0 → 0 | 18.6 → 19.3 | 2052.0 → 2056.7 | 77.6 → 80.0 | 47296 → 38092 |
| Hyper-V | sse2 | VP9 | 60 → 60 | 0 → 0 | 13.8 → 9.8 | 2004.0 → 1999.7 | 31.0 → 29.0 | 17664 → 13532 |
| Hyper-V | sse2 | HEVC | 60 → 60 | 0 → 0 | 15.1 → 16.7 | 2031.0 → 2040.8 | 57.1 → 66.0 | 23924 → 21140 |
| Hyper-V | sse2 | HEVC Main 10 | 60 → 60 | 0 → 0 | 23.6 → 26.3 | 2050.9 → 2058.7 | 78.1 → 83.8 | 39224 → 33668 |
| QEMU | i686 | H.264 160×96 | 48 → 48 | 0 → 0 | 36.6 → 38.0 | 2184.9 → 2166.2 | 161.2 → 157.9 | 3284 → 3096 |
| QEMU | i686 | H.264 720p60 | 1 → 1 | 64 → 64 | 88.3 → 88.3 | 3089.4 → 3138.5 | 407.8 → 447.3 | 16532 → 17472 |
| QEMU | i686 | H.264 1080p30 | 1 → 1 | 36 → 36 | 85.1 → 87.3 | 4035.0 → 4152.3 | 651.1 → 671.9 | 24904 → 24496 |
| QEMU | i686 | VP9 | 1 → 1 | 59 → 59 | 96.5 → 95.0 | 3416.6 → 3180.4 | 385.9 → 426.7 | 8648 → 9472 |
| QEMU | i686 | HEVC | 1 → 1 | 26 → 27 | 76.8 → 77.5 | 3623.3 → 3671.7 | 773.4 → 815.9 | 13444 → 11504 |
| QEMU | i686 | HEVC Main 10 | 1 → 1 | 27 → 27 | 78.7 → 79.8 | 3821.6 → 3829.6 | 850.9 → 886.9 | 20352 → 20304 |
| QEMU | sse2 | H.264 160×96 | 48 → 48 | 0 → 0 | 37.0 → 37.9 | 2170.2 → 2173.1 | 153.3 → 149.2 | 3172 → 3108 |
| QEMU | sse2 | H.264 720p60 | 1 → 1 | 64 → 64 | 89.9 → 87.3 | 3113.0 → 3134.4 | 391.8 → 435.7 | 17428 → 16588 |
| QEMU | sse2 | H.264 1080p30 | 1 → 1 | 36 → 36 | 86.6 → 85.8 | 3803.5 → 4194.8 | 626.5 → 644.8 | 24916 → 25020 |
| QEMU | sse2 | VP9 | 1 → 1 | 59 → 59 | 95.5 → 94.6 | 3613.2 → 3187.8 | 442.9 → 471.9 | 9596 → 9640 |
| QEMU | sse2 | HEVC | 1 → 1 | 26 → 27 | 76.7 → 77.6 | 3774.6 → 4091.0 | 805.8 → 871.4 | 11884 → 10956 |
| QEMU | sse2 | HEVC Main 10 | 1 → 1 | 26 → 26 | 75.9 → 76.5 | 4245.3 → 4444.4 | 857.8 → 908.2 | 17884 → 17072 |

Because several short CPU readings moved in opposite directions between
builds, we repeated the player comparison in a single guest per profile.
Three alternating pairs with both profiles running together measured
VP9 CPU at 15.3 → 10.4% i686 and 14.5 → 10.3% SSE2. For the other HD
codecs a separate test used five runs of each version per profile,
one VM at a time, alternating the order in pairs. These are medians.
Both versions showed every frame without audio underruns.

| Build | File | CPU % | First ms | KiB at 800 ms |
| --- | --- | ---: | ---: | ---: |
| i686 | hd.mp4 | 16.8 → 16.4 | 52.0 → 57.0 | 26352.0 → 22176.0 |
| i686 | fullhd.mp4 | 18.5 → 18.0 | 67.0 → 69.0 | 47320.0 → 38140.0 |
| i686 | g-hd-hevc.mp4 | 14.6 → 15.0 | 58.0 → 55.0 | 23824.0 → 21040.0 |
| i686 | g-hd-main10.mp4 | 20.6 → 20.8 | 75.0 → 73.0 | 39108.0 → 33552.0 |
| sse2 | hd.mp4 | 14.5 → 14.7 | 60.0 → 60.0 | 26376.0 → 22224.0 |
| sse2 | fullhd.mp4 | 17.4 → 17.6 | 66.0 → 68.0 | 47300.0 → 38116.0 |
| sse2 | g-hd-hevc.mp4 | 13.7 → 13.7 | 53.0 → 52.0 | 23928.0 → 21148.0 |
| sse2 | g-hd-main10.mp4 | 22.4 → 21.9 | 71.0 → 66.0 | 39224.0 → 33688.0 |

In the five-run comparison, CPU differences were within 0.5 percentage
points in either direction. The larger CPU increases in some short
runs did not repeat. First-frame time varied, including a 5 ms increase
on i686 at 720p60. The clearest consistent benefits were lower memory
and faster VP8 and VP9 decoding.

### Size and checks

| Build | Installed bytes | ISO bytes |
| --- | ---: | ---: |
| i686 | 31,187,589 → 31,322,757 | 32,419,840 → 32,555,008 |
| SSE2 | 32,915,409 → 33,054,673 | 34,148,352 → 34,287,616 |

Root and ISO growth stayed below 0.5%. Both Release image, instruction
and instruction fixture checks passed. The shared link still uses
-z text and verifies retained symbols, ELF permissions and the
instruction ceiling. No kernel changes were needed.

## Repeating the checks

Use a fresh directory, a normal player-enabled build and host FFmpeg
with the encoders listed in [local formats](playback-formats.md). The
large-file check needs room for a separate ISO of just over 2 GiB.

~~~sh
samples=$HOME/video-3h-samples
sh tools/playback-samples.sh "$samples" video
sh tools/format-samples.sh "$samples"
sh tools/playback-stress-samples.sh "$samples"
for build in "$HOME/build-i686" "$HOME/build-sse2"; do
    for mode in check formats stress associations large release stress-vhd; do
        sh tools/benchmark-video.sh "$build" "$samples" "$mode" || exit 1
    done
done
~~~

Use check for window controls and formats for the earlier decoder,
player, HDA and relaunch checks. Stress adds the new fixtures, queue
and decoder comparisons, switch and ten-cycle checks and 30-second
movie. Release requests 100 cycles and five minutes of playback.
The runs reported above used the same workloads in separate guest
invocations so a failure in one could be diagnosed independently.

The stress-vhd mode only prepares a disk. Boot a disposable copy with
two CPUs, start the appserver and wait for input initialization. Use
the following guest commands. The private mixer serves the timed sink.

~~~sh
/boot/pixels
/boot/formats
/boot/formatfast
/boot/formats --extra
/boot/formatfast --extra
/boot/formats --queues
/boot/formats --profile
/boot/formatfast --profile
/boot/videotest --check
/boot/mixcheck --player
/boot/mixcheck --player --switch
/boot/mixcheck --player --hd
/boot/mixcheck --player --sustained
/boot/mixcheck --player --cycles
/boot/mixcheck --player --release
~~~

Keep each test executable with its matching headers and shared libraries.
To repeat baseline comparisons, build the manual clients against the
old headers with the new API-specific tests omitted. Run the same media
on both versions. Remaining hardware and compatibility checks are in
[items 159 and 203](open-items.md).
