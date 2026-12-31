# Stage 3C — silent video

[Playback](playback.md) remains usable without the desktop. Link
`libplayback.so.1` for decoding and conversion. Link `libvideoview.so.1`
as well for a native view with its own local-file session. Neither goes
into the default image yet. The future MediaPlayer port and other clients
can use the same presentation code.

## 3C.1 and 3C.2 — pixels

[PlaybackFrame::Picture](../system/sys/include/media/playback.h) borrows
the three decoded planes, signed byte strides, range, matrix, sample
aspect ratio and chroma position. Keep the frame alive. Use
[VideoPicture::Fit and VideoConverter::Convert](../system/sys/include/media/video.h)
on one consumer thread with the actual writable byte count and row pitch.
The caller owns the raster. Negative status indicates failure.

* 8-bit planar 4:2:0 to opaque RGB32 (B, G, R, 255 in memory) or RGB565.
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
