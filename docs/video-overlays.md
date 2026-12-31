# Stage 3C.5 — player controls over video

The [silent player](video-presentation.md) uses the new optional
[VideoControls](../system/sys/include/media/videocontrols.h) view.
Move the pointer over the picture to reveal the bar. Click play/pause,
click or drag the timeline to seek, or use the right-hand fullscreen
button. The time display previews the drag. Release sends one seek.
A paused seek keeps the selected time on the bar until playback resumes.
The picture itself stays paused. The bar slides over 160 ms and retracts
after 2.5 seconds of inactivity. A drag holds it open. Space, R, F and Q
still work. At EOF the play button starts over.

## Reuse

* Derive from VideoControls for the standard bar. Implement ControlInvoked
  for PlayPause, SeekTo (absolute microseconds) and Fullscreen. The player
  owns file reopening, shortcuts and window policy. SetControls chooses
  Automatic, Hidden or Visible. RevealControls also works from shortcuts.
  Forward desktop activation and use controls on the window thread or
  under its lock, just like VideoView.
* For other artwork derive from [VideoView](../system/sys/include/media/videoview.h)
  and override PaintOverlay. It receives the fitted picture rectangle,
  displayed timestamp, frame and file durations, pending seek, pause
  and completion state. This is also where a future client could draw
  subtitles, a volume display or notifications. A VideoControls subclass
  can draw additional content and call the base hook for the standard bar.
* The hook runs after the picture, before the existing Window::Sync.
  Queue drawing only. Avoid blocking, control calls or changing the window
  hierarchy here. Keep bitmap data alive and stable through Sync. The
  view restores copy mode and black foreground. Restore other state that
  custom drawing changes. Rebuild clients with the updated C++ headers.

## Cost and limits

The bar shares the existing view library. No extra surface the size of
the video, server changes, driver changes, kernel changes or new libraries
are required. The window lazily allocates one shared RGBA32 bitmap at
most 760×56 (166.25 KiB of pixels before padding). Its width is the
view width minus 32 pixels up to that cap. At 640×360 it is 608×56.
It caches the panel and glyph shapes, updates the timeline strip when
the thumb moves, and uses the existing bitmap blend and text paths.
Hiding skips all bar drawing. The cache can be reused until close.
Narrow bars omit time labels. Views smaller than 184×72 omit the bar.

Regular video paints advance the transition. A one-shot timer requests
a redraw of the bar region if no picture arrived for 40 ms. Paused and
finished views use 16 ms ticks just during the slide. There is no polling
during steady playback or after hiding. A paint already queued before
Hide must leave a pending picture untouched until the view is visible.

The stripped view library grew from 34,492 bytes to 46,860 on i686 and
50,956 on SSE2. The library and test application remain off the base
image. Review that budget before installation.

## Manual checks and performance

Use the [Stage 3C fixtures and Release disks](video-presentation.md#manual-reproduction).
The benchmark is outside CTest and the default image. In Arch WSL run

```sh
for cpu in i686 sse2
do
    sh tools/benchmark-video.sh "$HOME/build-$cpu" "$samples" overlay-quick
done
```

Use `overlay` for longer runs and `check` for the controls checks alone.
For Hyper-V follow the VHD instructions in the same guide, replacing the
reference and benchmark calls in the guest with `/boot/videotest --overlay`.
Keep `/boot/pixels` and `/boot/videotest --check`. Run only on a disposable
test desktop. The existing controls test minimizes its windows.

Both profiles passed in both guests. Checks included inactive and hidden
views, a stale paint after hiding, pause and resume, timed show and hide,
drag and release, cancelling a button press, fullscreen, resizing and
closing during playback. QEMU also passed on Pentium III and Pentium II
with MMX and FXSR disabled on the latter. QEMU exercised actual pointer
input. Hyper-V invoked the same callbacks inside the guest. Comparing
paused QEMU captures before and after auto-hide found differences only
inside the bar, both windowed and fullscreen.

### Measuring presentation

Each VM used two virtual CPUs and 512 MiB. To isolate drawing, the manual
client retained a decoded 720p frame and timed painting through Sync.
Each cell is the median of three batch means in milliseconds per paint.
The order rotated across batches. Each batch contained 100 paints on
Hyper-V or 20 on QEMU. The animation test repeatedly slides the same
bar in and out over 20 paints. Partial visibility reduces the area to
blend. Visible means fully extended. Hidden skips drawing the controls.
These timings include the underlying picture and exclude decode and
conversion. A separate playback run exercised the real automatic reveal.
The QEMU figures below use one guest at a time.

| VM | Build | View | Hidden | Visible | Animated |
|---|---|---|---:|---:|---:|
| Hyper-V | i686 | 640×360 | 0.100 | 0.150 | 0.130 |
| Hyper-V | i686 | 1024×768 | 0.280 | 0.341 | 0.312 |
| Hyper-V | SSE2 | 640×360 | 0.100 | 0.150 | 0.131 |
| Hyper-V | SSE2 | 1024×768 | 0.272 | 0.360 | 0.318 |
| QEMU | i686 | 640×360 | 1.248 | 2.760 | 2.098 |
| QEMU | i686 | 1280×800 | 3.623 | 5.963 | 4.724 |
| QEMU | SSE2 | 640×360 | 1.162 | 2.589 | 2.192 |
| QEMU | SSE2 | 1280×800 | 3.270 | 4.821 | 4.343 |

At 640×360 the visible bar added about 0.050 ms per paint in Hyper-V
and 1.43–1.51 ms in QEMU TCG. Fullscreen costs varied with the guest.
The initial slide timer caused ten extra repaints per automatic reveal
in each Hyper-V configuration. Advancing on incoming frames reduced
that to zero in all four. QEMU used two or three fallback repaints.

### End-to-end playback

Both Hyper-V builds showed all 120 frames at 720p60 and all 60 at
1080p30 in each of the three modes and both view sizes. Neither
clock resets nor frame drops were recorded. The additional automatic
reveal run also displayed all 120 HD frames. These are short, downscaled
tests. QEMU could not sustain 720p60 even when hidden. Across the
four configurations it skipped 16–20 of 30 frames when hidden,
17–20 when visible and 18–23 when animated.

Uncapped 720p input, in FPS through the final server synchronization,
including startup. Each run used 120 frames in Hyper-V or 20 in QEMU.

| VM | Build | View | Hidden | Visible | Animated |
|---|---|---|---:|---:|---:|
| Hyper-V | i686 | 640×360 | 362.34 | 247.78 | 273.81 |
| Hyper-V | i686 | 1024×768 | 142.26 | 116.27 | 133.10 |
| Hyper-V | SSE2 | 640×360 | 340.63 | 341.66 | 341.73 |
| Hyper-V | SSE2 | 1024×768 | 159.44 | 144.07 | 154.73 |
| QEMU | i686 | 640×360 | 16.20 | 16.07 | 18.24 |
| QEMU | i686 | 1280×800 | 12.52 | 12.20 | 14.43 |
| QEMU | SSE2 | 640×360 | 18.46 | 17.84 | 18.70 |
| QEMU | SSE2 | 1280×800 | 16.25 | 16.19 | 15.38 |

Use the retained-picture measurement to estimate rendering cost.
Startup, decoding, scaling and other host work varied substantially
across the short end-to-end runs. For example, before the overlay
change at 194e1e106 the original 640×360 test gave 184.73 and 437.42
FPS in Hyper-V and 9.71 and 18.01 in QEMU (i686 then SSE2, 18 QEMU
frames). The variation even with controls hidden prevents attributing
those differences to the overlay. Repeat on idle physical hardware
before drawing conclusions about small CPU or throughput differences.
