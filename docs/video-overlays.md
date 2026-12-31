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
