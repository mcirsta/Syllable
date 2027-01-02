# Graphics follow-ups after framebuffer protection

Starting point is [the private framebuffer and its measurements](framebuffer.md)
at `20465433c`. This is a list to revisit. The order below is a suggestion.
[Open items](open-items.md) tracks known gaps in the current system.

Keep the live display in the application server. Programs can write their own
shared bitmaps. Keep command batching, clipping, direct drawing of opaque
windows and the software fallback. Avoid extra full-screen copies, polling and
per-pixel permission checks. Add a new interface when its first user needs it.

## Access and lifetime

- [ ] **Message ports** (item 167). Authenticate the sender in the kernel and
  restrict who can receive. Check application, window and reply ports. The
  current handle checks establish ownership within the receiving application.
  They do not prove who sent a request. Test two programs under the same UID.
- [ ] **Physical display memory** (items 102 and 167). Review root's ability to
  map arbitrary physical memory via `remap_area()`. Consider a mapping scoped
  to the open device and its permitted range. Preserve exclusive display
  ownership, console handoff and recovery after a server crash.
- [ ] **Grant lifetime** (item 167). Narrowing a grant leaves existing mappings
  intact, and fork can pass them on. Before lending reusable device buffers,
  define when access ends and how buffers are retired or cleared. Test fork,
  exec, client death, PID reuse, allocation failure and server restart. A
  temporary grant of the live screen would not provide temporary access.
- [ ] **Published icons**. The Dock receives a 24 by 24 snapshot for RGB32
  and RGBA32. Check other formats, scaling quality and replacement while the
  Dock is running before broadening support. Keep the client's raster private.

## Software renderer

- [x] **Opaque fills and copies**. [Stage 2A](renderer.md) covers CPU
  selection, RGB32 fills, same-format copies and overlapping moves.
  Keep the guarded pixel checks and the shared-bitmap integration test.
- [x] **Blending and text**. [Stage 2D](renderer-blending.md) accelerates
  alpha fills, bitmap blends and glyphs while retaining MMX and scalar
  paths. Keep the coverage, palette and clipping comparisons.
- [x] **Scaling**. [Stage 2C](renderer-scaling.md) replaces the generated
  row code and its shared lock with fixed-point sampling and optional
  SSE2 enlargement. Keep the guard-page and clipped-image comparisons.
- [x] **Drawing command batching**. [Stage 2B](renderer-batching.md) batches
  compatible layout changes, coalesces damage and sends one visibility
  command per subtree. Keep the pixel, clipping and mouse tests.
- [x] **Partial updates**. [Stage 2E](renderer-damage.md) measures the
  desktop walk after drawing, including a second window with 120 views.
  Direct draws skip redundant walks. The line renderer reports tighter
  rectangles to the driver.
- [ ] **Future backbuffer driver**. When a driver actually allocates
  window backbuffers, measure bytes copied for a caret, text selection
  and scrolling. Test bounded dirty rectangles, occlusion and full-view
  fallback on that driver. The current two drivers draw directly.

Stop general renderer tuning here. Reopen it for a repeatable application
bottleneck, a missed frame budget or a meaningful memory saving. Small
timing changes alone do not justify another implementation.

### Renderer follow-ups from Stage 2D

- [x] **Font lock contention** (item 150). [Stage 2F](renderer-fonts.md)
  retains a font instance across each plain string and releases the
  shared lock for clipping and drawing. The Hyper-V driver reports one
  union of clipped glyph rectangles per screen batch.
- [ ] **Font checks on hardware**. Repeat the one, two and four-client
  tests on a physical multicore machine. Include a live font directory
  rescan with an active face removed. Leave formatted text alone unless
  a real application shows a bottleneck.
- [ ] **Palette and character index fallbacks**. Exercise the temporary
  palette under allocation failure and the uncached lookup for indices
  above 65534. Check rendering and measurement with the same font.
- [ ] **Short drawing measurements**. Repeat the [short and long
  batches](renderer-blending.md#longer-checks) on hardware. Track
  per-frame latency alongside throughput, especially fills and scaling.
  Record process memory separately from the whole-guest view-tree delta
  when per-process accounting is available.

## Programs and presentation

- [x] **Shared playback platform**. Syllable's
  [MediaPlayer](../system/apps/media/mediaplayer/MediaPlayer.cpp) is
  the first desktop client. Other players can reuse decoding, buffering,
  seeking, audio/video sync, transport controls and presentation.
- **Discarded ports.** The VLC and MPlayer ports are retired. Their old
  Builder recipes and patches remain historical references. Build future
  native players on the shared playback platform.
- [x] **Local decoding and seeking**. [Stage 3B](playback.md) adds
  FFmpeg 9.1, a bounded queue and reusable frame references. Both CPU
  profiles passed the manual QEMU and Hyper-V checks.
- [x] **Optimized shared decoder**. [Stage 3B.1](playback.md#stage-3b1--position-independent-assembly)
  retains i386 assembly in one shared library with no text relocations.
  Review the image budget and distribution terms before installation.
- [x] **Silent video**. [Stage 3C.1–4](video-presentation.md) converts,
  scales and schedules frames in a reusable view. The off-image test
  program exercises native shared bitmaps, controls and fullscreen.
- [x] **On-screen video controls**. [Stage 3C.5](video-overlays.md)
  adds an optional shared transport bar and an overlay painting hook
  for other players. Keep hardware video planes a separate decision.
- [x] **Audio output and synchronization**. [Stage 3D](playback-audio.md)
  adds HDA, shared audio sessions, audio-led video and volume controls.
- [x] **[Stage 3E, on-demand audio mixer](audio-mixer.md)**. Shared PCM
  output supports up to 16 clients with separate clocks, controls and
  explicit area grants. The service exits when idle. See item 203 for
  the remaining physical hardware and latency checks.
- [x] **[Stage 3F, MediaPlayer](mediaplayer.md)**. The desktop image includes
  a native client for local audio and video on both CPU profiles.
- [x] **[Stage 3G, local media formats](playback-formats.md)**. Shared
  audio and video decoders, SDR 10-bit presentation and desktop associations.
- [x] **[Stage 3H, playback and performance](playback-performance.md)**.
  Smaller video queues, paused previews, cooperative cancellation, track
  selection, damaged streams, MPEG and VPx assembly and manual release runs.
- [x] **[Stage 3I, audio outputs](audio-outputs.md)**. HDA discovery and
  routing, shared device selection, recovery and playback diagnostics.
  Physical machine validation remains under items 160 and 203.
- [x] **[Stage 3J, mixer deadlines and frame delivery](playback-pacing.md)**.
  Classify gaps, allow a late stream one bounded wait and measure HD
  playback and transitions off-image. Keep synchronized bitmap reuse.
  See item 203 for hardware and VirtualBox follow-up.
- [x] **[Stage 3K, playback reliability](playback-reliability.md)**.
  Record x87 faults, trace HDA and decoder timing off-image, allocate
  video bitmaps before the first full write and verify guest exit status.
  Intermittent faults, long frame intervals and device gaps remain in item 203.
- [x] **[Stage 3L, decoder stalls and audio continuity](playback-stalls.md)**.
  Populate large video planes without pinning them, apply the packet
  worker priority to codec threads and submit complete resampled periods.
  Keep the existing mixer deadlines. See item 203 for remaining gaps.
- [x] **[Stage 3M, playback under overload](playback-overload.md)**.
  Catch up on indexed video when decoding cannot recover unaided.
  Drive controls and background completion from playback progress.
  Retain the current mixer deadlines. Item 203 tracks remaining limits.
- [x] **[Stage 3N, audio continuity and startup](playback-startup.md)**.
  Prepare the shared PCM pages at open, account for the age of the device
  position and separate startup intervals from steady playback. Keep extra
  video pre-roll in the manual trace. Item 203 tracks late mixer wakeups.
- [x] **[Stage 3O, poll deadlines and fresh frames](playback-deadlines.md)**.
  Charge descriptor setup to the timeout, trace late waits on demand and
  distinguish resize, repaint and new pictures. Keep scheduler policy and
  video catch-up unchanged. Item 203 tracks delays after dispatch.
- [x] **[Stage 3P, interrupt-driven audio refill](playback-refill.md)**.
  Wake the mixer on HDA progress with a bounded timeout. Measure
  first-picture phases and correlate device progress with mixer waits.
  Buffering and decoder startup are unchanged.
- [x] **[Stage 3Q, mixer CPU cost](playback-mixer-cpu.md)**.
  Reuse device samples between refills. The final matched VirtualBox
  medians passed the 5% limit against 3O. Keep the kernel and writer
  protocol unchanged. Item 203 tracks multi-client and hardware checks.
- [x] **[Stage 3R, playback reliability](playback-readiness.md)**.
  Run sustained three-client playback, real desktop transitions, HDA
  interruption and memory pressure checks on disposable guests. Item 203
  tracks physical sleep, output timing and outstanding observations.
- [x] **[Stage 3S, HDA command recovery](playback-hda-recovery.md)**.
  Recheck late replies, bound controller recovery and verify player
  reconnection. Keep timing diagnostics and fault injection off by default.
- [ ] **AV1**. Deferred by the owner. Evaluate the decoder, CPU cost,
  image size and hardware options separately.
- [ ] **Player on hardware** (items 150 and 159). Validate sustained A/V playback.
  Keep overlays and server or kernel changes conditional on measurements.
- [x] **Native graphics demo**. [Stage 3A](renderer-frames.md) covers
  sprites, scrolling, shared frame updates, overlap, resizing, fullscreen,
  input and desktop switching on both CPU profiles in QEMU and Hyper-V.
  All 3,840 timed frames met their guest deadlines at 60 Hz.
- [ ] **Games on hardware**. Check physical input-to-display latency,
  tearing and sustained frame pacing in windowed and fullscreen modes.
  The demo measures from the input callback through server completion.
- [ ] **Presenting frames**. If measurements justify it, let a program submit
  a completed buffer and wait for a completion event before reusing it.
  Compare double buffering with drawing only changed regions. Bound queued
  frames and memory. Avoid waiting for a round trip on every drawing command.
- [ ] **Fullscreen page flipping**. On capable hardware the server can select
  an eligible program buffer for direct scanout. Check format, pitch, size,
  visibility, cursor and synchronization first. Fall back to normal drawing
  when a menu appears, focus changes, capture starts or the display mode
  changes. Test client crashes and prevent stale pixels crossing sessions.
- [ ] **Screenshots and magnification** (item 150). Restore Print Screen and
  port the Camera dock plugin and bzoom. Both old callers still reference
  the removed `Desktop::GetFrameBuffer()`. Authorize a one-shot snapshot
  or a clipped region. A magnifier only needs pixels around the pointer.
- [ ] **Recording and screen sharing**. Define explicit user authorization,
  visible session state and stop behaviour. Use reusable capture buffers
  and change notifications. Stop on logout or session change. Verify that
  no capture work runs when idle and that overlays follow the capture policy.

## Display drivers and measurements

- [x] **Framebuffer caching and lifetime**. [Stage 1](framebuffer.md) covers
  the QEMU display and Hyper-V. Keep the platform default on Hyper-V.
  The tests cover cache selection, mode changes, repeated handoffs and
  recovery after the application server is killed.
- [ ] **Hardware coverage** (items 89, 102 and 180). Measure physical cards,
  including screen reads. Try a machine needing new WC MTRRs, an unaligned
  framebuffer, padded scanlines and other pixel depths when supported.
- [ ] **Overlays**. Test create, update, resize, replacement and teardown with
  a real driver. Grant only the separate video surface. Verify bounds,
  clipping, color keys, failed grants and cleanup when the client disappears.
- [ ] **Acceleration and new drivers**. Evaluate virtio-gpu and the hardware
  actually needed. The 14 legacy hardware drivers are unported reference
  code. Start with mode setting and measured blit or scaling bottlenecks.
  Add page flipping or GPU rendering only with a real workload and a working
  software fallback. Keep device management out of individual applications.
- [ ] **Repeatable measurements**. Run `sh tools/benchmark-drawing.sh`,
  `sh tools/benchmark-framebuffer.sh` and the [blending, text and
  scaling benchmarks](renderer-blending.md#reproducing-the-measurements)
  plus [partial updates](renderer-damage.md#release-benchmark) and
  [frame timing](renderer-frames.md) on
  comparable Release builds.
  Keep the [5% budget](lightweight-policy.md).
  Add video, overlay and capture measurements as they become available.
  Record median and slow frames, CPU, bandwidth, resident memory and idle
  wakeups. The current RAM figure is system-wide. QEMU software drawing does
  not establish hardware performance.

## Intel N6000 graphics plan

The [Pentium Silver N6000](https://www.intel.com/content/www/us/en/products/sku/212330/intel-pentium-silver-n6000-processor-4m-cache-up-to-3-30-ghz/specifications.html)
has integrated UHD Graphics with 32 execution units and Quick Sync Video.
Use Jasper Lake as a candidate for a native driver. The following are
experiments for physical hardware. Keep the software renderer available
throughout and leave display ownership with the application server.

- [ ] **Display first**. After mode setting, try a hardware cursor to avoid
  restoring and redrawing the pixels under the pointer. Test synchronized
  page flips for full-screen games. Scan out an eligible application surface
  directly and return to normal drawing when menus or other windows cover it.
- [ ] **Video**. Check plane formats, scaling limits and colour conversion
  on the actual display. Try presenting a video surface on a separate plane,
  then test hardware decoding into compatible buffers. Count copies from
  decode to scanout. Check clipping, subtitles and capture with the fallback.
- [ ] **Large copies**. Compare the copy engine with the CPU for scrolling,
  window moves and large bitmap transfers. Include buffer synchronization
  and check overlapping source and destination rectangles.
- [ ] **Blending and text**. Use the render engine for batches of textured
  rectangles such as translucent windows, scaled icons and glyph masks.
  Reuse uploaded masks across a batch. Keep isolated labels and small buttons
  on the CPU unless measurements show a gain. Check rounding, coverage,
  destination alpha and clipping against the software reference.
- [ ] **Dispatch**. Sweep rectangle sizes and batch counts on the N6000.
  Measure end-to-end frame time, CPU use and memory traffic, including
  uploads, readbacks and waits. Choose thresholds from those results and
  avoid switching engines for every small draw. Keep benchmarks manual.

References for driver work include [Intel graphics engines](https://docs.kernel.org/5.10/gpu/i915.html),
[display planes and flips](https://docs.kernel.org/7.2/gpu/drm-kms.html)
and [Intel's media driver](https://github.com/intel/media-driver).
