# Stage 3C — silent video

[Playback](playback.md) remains usable without the desktop. Link
`libplayback.so.1` for decoding and conversion. Link `libvideoview.so.1`
as well for a native view with its own local-file session. Both ship on
the desktop image. [MediaPlayer](mediaplayer.md) and other clients
can use the same presentation code. [Stage 3C.5](video-overlays.md)
adds an optional shared control bar and custom overlay hook.

## 3C.1 and 3C.2 — pixels

[PlaybackFrame::Picture](../system/sys/include/media/playback.h) borrows
the three decoded planes, signed byte strides, range, matrix, sample
aspect ratio and chroma position. Keep the frame alive. Use
[VideoPicture::Fit and VideoConverter::Convert](../system/sys/include/media/video.h)
on one consumer thread with the actual writable byte count and row pitch.
The caller owns the raster. Negative status indicates failure.

* 8-bit or [10-bit SDR](playback-formats.md) planar 4:2:0 to opaque
  RGB32 (B, G, R, 255 in memory) or RGB565.
  BT.601 and BT.709 support limited and full range. Untagged video defaults
  to limited range and BT.709 from 720 lines up, otherwise BT.601. An
  explicitly unsupported matrix returns ENOTSUP. This is SDR matrix
  conversion without transfer, primaries or HDR processing.
* Direct conversion pairs each chroma sample with a 2×2 luma group.
  The default Area filter averages each plane at exact 2×, 3×, 4× and
  6× reductions to even widths and heights. Both preserve coded chroma
  grouping. Other ratios use bilinear interpolation at pixel centres
  with the source chroma location. Nearest and Bilinear are selectable.
  The converter caches coordinates and a few rows. It never needs a
  full-resolution RGB intermediate for reduction.
* i686 selects SSE2 for paired RGB32 rows when SSE, SSE2 and FXSAVE
  are advertised. Older MMX CPUs can use integer half-size filtering.
  The scalar path covers tails, odd final rows, RGB565 and machines
  without SIMD. There is no new codec dependency.
* The view converts to the fitted size when reducing. For enlargement
  it normally sends the native picture and a destination rectangle to
  the server. Set `serverUpscale = false` for client-side filtering.

## 3C.3 and 3C.4 — view and clock

Attach a [VideoView](../system/sys/include/media/videoview.h) to a window
and call Open. Use the window thread or hold its lock for controls.
Forward DesktopActivated to SetActive. An immediate negative Open result
means startup failed. File and playback errors arrive on the window
thread via PlaybackEnded and in Stats. Seek takes microseconds, discards
a pending frame and resets pacing. It returns false after completion.
Reopen to restart. Close joins the worker and releases both slots.
WaitForEnd is for callers outside the UI loop.

The presentation thread takes references from the bounded decoder queue
and discards sound. It converts into the retired shared bitmap. The window
allocates and replaces bitmaps only when needed. One pending frame triggers
invalidation. Painting fits the image, fills any bars and waits for
Window::Sync before releasing the slot for reuse. Redraws use the retained
front image. With no paint while hidden or minimized, the producer waits
and the decoder queue fills and sleeps. There is no frame polling timer.

The first converted frame anchors the monotonic clock. Later frames use
their own presentation timestamps. Missing durations fall back to 40 ms
after the decoder's frame-rate fallback. A frame already past its end is
skipped before conversion. If decoding cannot catch up for 100 ms since
the last presentation, the silent clock restarts on a new picture.
Resume and long stalls waiting for paint also reset timing. This favors
visible progress under overload. Audio will need a separate master clock.

## Manual reproduction

Use the [Stage 3B host setup](playback.md#manual-reproduction) and
Release disk images. The fixture generator also needs the host setsar
and setpts filters. A host build of FFmpeg 9.1 with libx264 was used.
No timing test runs in CTest, the default build or normal CI.

```sh
samples=$HOME/video-fixtures
sh tools/playback-samples.sh "$samples" video
for cpu in i686 sse2
do
    sh tools/benchmark-video.sh "$HOME/build-$cpu" "$samples" quick
    sh tools/benchmark-video.sh "$HOME/build-$cpu" "$samples" vhd
done
CPU_MODEL=pentium3 sh tools/benchmark-video.sh ~/build-i686 "$samples" check
CPU_MODEL=pentium2,mmx=off,fxsr=off sh tools/benchmark-video.sh ~/build-i686 "$samples" check
```

`check` runs the functional QEMU checks. `quick` adds shortened timing
runs and `bench` uses the full timings. `vhd` prepares a fixed disk for
Hyper-V. Copy video.vhd to Windows, set $vhd to its path and run the
following from the fork in PowerShell with a fresh output directory.
Use only a disposable guest. The controls check minimizes all windows
on that test desktop.

```powershell
$name = 'video-' + [guid]::NewGuid().ToString('N')
.\tools\hyperv-run.ps1 -Disk $vhd -Out $name -Name $name -Cpus 2 -Boot 6 -Wait 300 -PowerOff `
    -Say '/usr/bin/appserver > /boot/appserver.log 2>&1 & sleep 4; export LD_LIBRARY_PATH=/boot; /boot/pixels && /boot/videotest --check && /boot/videoref && /boot/videotest --bench; echo timed$((42+$?))'
```

Check for `timed42` on serial1 and inspect serial2 for kernel errors.
The truncated fixture deliberately produces a missing MP4 metadata
diagnostic. To use the silent player on this disk, start the appserver,
set `LD_LIBRARY_PATH=/boot` and run `/boot/videotest /boot/hd.mp4`.
Move the pointer over the picture for controls. Space pauses or resumes,
R restarts, F toggles fullscreen and Q or Escape exits.

## Release checks and measurements

Two virtual CPUs and 512 MiB per guest. Both i686 and SSE2 passed the
pixel and view checks in QEMU TCG and Hyper-V. QEMU also passed on
Pentium III and Pentium II with MMX and FXSR disabled on the latter.
The existing decoder checks passed in both QEMU builds, including
the fixed-address reference and concurrent decoder clients.

* Independent floating-point matrix checks allowed one channel level
  of error. The RGB565 output matched quantizing RGB32. Tests included
  negative strides, padding, unaligned output, odd sizes, invalid buffers,
  exact box reductions, interpolation and nearest selection.
* An eight-frame MP4 carried full-range BT.709, centred chroma, 4:3
  sample aspect ratio and presentation times of 0, 100, 200, 300, 400,
  600, 800 and 1000 ms. The host decoder confirmed the tags and times.
  The guest checked the tags and elapsed time to the last frame.
* The tests exercised a bad file, pause and seek, redraw while paused,
  resize, desktop activation callbacks, hide, restore, overlap between
  two views in separate windows, fullscreen, close during playback,
  minimize and restore. QEMU also exercised the interactive program
  through keyboard input and captured windowed and fullscreen images.

### Comparison method

Stage 3B.1 only decoded. The pre-change run used the original library
at `15a63cae2` and a [reference client](../system/sys/kernel/kernel/tests/video_reference.cpp)
that converted a complete picture with scalar integer math, drew one
shared bitmap with server scaling, then waited for Sync. The final
paired run reran that client first in the same boot as the new view
with the same decoder, profile and files. Host load varied substantially.
Use the paired figures to compare the paths. These runs include file
open and the first frame and may favor the second client through caching.
Scaling quality also differs. These are short end-to-end comparisons.

Unpaced FPS counts completed frames through the last Sync. No frames
were dropped in this mode. CPU and free-page readings cover the whole
guest. The view releases the decoder before its final memory sample,
while the reference keeps it open. Do not compare these deltas as peak
memory. At 640×360 the two RGB32 rasters together need 1,800 KiB before
row padding, versus 8,100 KiB for one 1920×1080 reference raster.

The initial reference alone at 640×360 gave the following FPS.

| Guest | Build | 480p | 720p | 1080p | 2160p |
|---|---|---:|---:|---:|---:|
| Hyper-V | i686 | 130.66 | 81.22 | 36.85 | 6.95 |
| Hyper-V | SSE2 | 170.28 | 94.40 | 43.28 | 7.92 |
| QEMU | i686 | 5.84 | 4.28 | 1.72 | 0.27 |
| QEMU | SSE2 | 8.91 | 5.57 | 2.67 | 0.27 |

### Paired throughput in FPS

Each cell gives reference → view. Hyper-V used 48, 120, 60 and 12 frames.
QEMU used 48, 18, 12 and 3. The first QEMU SD baseline used 12 frames.
A short follow-up had an SSE2 SD slowdown of 6.6% despite faster conversion,
so the final paired SD test used the complete clip in both clients.

| Guest | Build | 480p → 360p | 720p → 360p | 1080p → 360p | 2160p → 360p |
|---|---|---:|---:|---:|---:|
| Hyper-V | i686 | 242.13 → 301.79 | 125.31 → 336.92 | 58.36 → 149.94 | 9.54 → 23.99 |
| Hyper-V | SSE2 | 257.96 → 333.23 | 143.12 → 439.34 | 56.05 → 170.37 | 9.11 → 27.70 |
| QEMU | i686 | 17.87 → 23.74 | 9.52 → 15.90 | 4.13 → 6.86 | 0.45 → 0.80 |
| QEMU | SSE2 | 23.57 → 26.26 | 6.98 → 17.81 | 3.01 → 7.69 | 0.39 → 0.99 |

For the larger window Hyper-V used 120 and 60 frames. QEMU used 12 and 9.

| Guest | Build | Output | 720p input | 1080p input |
|---|---|---|---:|---:|
| Hyper-V | i686 | 1024×576 | 125.60 → 168.70 | 50.82 → 105.43 |
| Hyper-V | SSE2 | 1024×576 | 139.61 → 178.77 | 58.39 → 126.85 |
| QEMU | i686 | 1280×720 | 8.27 → 11.63 | 3.58 → 4.73 |
| QEMU | SSE2 | 1280×720 | 6.29 → 13.72 | 2.81 → 5.39 |

1080p to 640×360, times in ms. RGB includes filtering in the view.
Draw measures the copy through server synchronization. It excludes
waiting for the view's paint callback. First includes startup.

| Guest | Build | Mean RGB | Mean draw | First |
|---|---|---:|---:|---:|
| Hyper-V | i686 | 15.624 → 1.893 | 0.317 → 0.100 | 156.06 → 86.27 |
| Hyper-V | SSE2 | 15.282 → 1.711 | 0.329 → 0.081 | 136.06 → 79.02 |
| QEMU | i686 | 180.252 → 32.511 | 5.120 → 1.299 | 1202.20 → 772.73 |
| QEMU | SSE2 | 283.856 → 26.783 | 1.949 → 1.524 | 1149.71 → 623.32 |

For a 160×96 picture enlarged to 600×360, server scaling won in every
pair. Hyper-V SSE2 reached 960 versus 328 FPS for client-side filtering,
and QEMU SSE2 reached 59 versus 36. Keep server enlargement as the default.
The view adds 34,492 stripped bytes. The decoder library grew by 12,332
bytes on i686 and 36,908 on SSE2. Both shared libraries link without text
relocations. The installed image budget is unchanged.

### Timed presentation

Both Hyper-V builds displayed every frame in the final two-second tests,
with no overload resets. A previous 1024×576 SSE2 run missed one of
120 frames at 1080p60. The table shows total guest CPU use as a percentage
of both vCPUs. The clock starts on the first converted picture, so wall
time including startup is slightly longer than two seconds.

| Build | Output | 720p60 | 1080p30 | 1080p60 |
|---|---|---:|---:|---:|
| i686 | 640×360 | 16.9 | 20.2 | 34.3 |
| SSE2 | 640×360 | 13.1 | 16.2 | 26.9 |
| i686 | 1024×576 | 28.9 | 23.1 | 42.9 |
| SSE2 | 1024×576 | 26.9 | 20.9 | 38.2 |

QEMU showed all 48 SD frames. At 640×360 it fell behind on HD.
Each entry shows frames displayed / skipped / overload clock resets.

| Build | 720p60 | 1080p30 | 1080p60 |
|---|---:|---:|---:|
| i686 | 10 / 20 / 5 | 9 / 6 / 4 | 10 / 5 / 4 |
| SSE2 | 11 / 19 / 4 | 9 / 6 / 3 | 9 / 6 / 4 |

The HD goals were met for these short downscaled Hyper-V tests.
Physical displays, sustained playback, native 1080p output, A/V sync
and actual scanout latency remain unmeasured. These results give no
reason yet to change the server or kernel for this path.
