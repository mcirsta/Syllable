# Stage 2E. Partial screen updates

The framebuffer and Hyper-V drivers draw directly into the screen. Neither
initializes the display driver's allocator for offscreen video memory.
`TopLayer::LayerFrameChanged` tries to allocate a backbuffer for a normal
window and falls back to the screen. The system memory fallback is disabled.
Debug traces confirmed direct drawing on both guests, even without
`WND_SINGLEBUFFER`. The two windows in the layout test exercise the default
and explicitly single-buffered modes. Neither currently exercises a real
driver backbuffer.

Two changes were worth keeping.

- A packet containing only pen, colour, font, drawing mode or selection
  state has no pixels to present. Ordinary direct line, fill, bitmap and
  text drawing also finishes in the driver. These packets can skip the
  final exclusive layer gate and desktop paint walk. A mixed packet
  remembers if any command needs the update. Layout, invalidation,
  copying, scrolling and paint completion retain their normal processing.
  Window selector previews and real backbuffers still receive draw
  updates. Sync replies still follow command processing.
- A line used to report the entire view clip as the destination of
  `LockBitmap` and `UnlockBitmap`. The 16-bit and 32-bit renderers now
  report the intersection for axis-aligned lines and the bounds of
  fully visible diagonals. A clipped diagonal keeps the conservative
  clip because the rasterizer and clipper may round differently.
  Hyper-V already merges changes into one rectangle and waits between
  notifications. The notification thread and its timing are unchanged.

No new queue, per-layer allocation, driver interface or client API is
needed. The old whole-view fallback remains for future drivers that
actually allocate backbuffers.

## Measuring a packet

Build a Debug image with `-DSYLLABLE_RENDER_STATS=ON`, redirect appserver
stderr to a file and run `/boot/damagebench trace` once. The option is
off by default. The `present` lines count layer visits during updates,
exclusive gate closes and screen destination rectangles per dispatch
thread. `pixels` sums rectangle areas, including overlap and uncovered
pixels inside glyph masks. `copies` is the part with a source bitmap.
`finish_us` times the final update, often below guest clock resolution.
These counters measure the driver's input. Actual bytes transferred by
the host display and input-to-display latency are outside the measurement.

On both Debug guests a pen-only packet visited four layers and closed
the gate once before this change. Now it does neither. With 120 controls
in another window, the QEMU trace went from 126 visits to zero. On both
guests a 1×16 caret went from one rectangle covering 268,800 pixels to
one covering 16. The typing packet went from 269,224 to 442 pixels across
three rectangles. The scroll packet still copied 258,560 pixels and the
full bitmap still copied 268,800. Neither caret case copied a backbuffer.

## Release benchmark

Run from the repository root with both [Release images](cpu-builds.md)
built. The optional second argument selects the client build.

```sh
sh tools/benchmark-damage.sh ~/build-i686
sh tools/benchmark-damage.sh ~/build-sse2 ~/build-i686
```

All timing programs are explicit targets outside the default build and
CTest. The helper prints the log directory. On Hyper-V copy the clients
into the AFS root of a text-mode disk copy, convert it to a fixed VHD and
use `tools/hyperv-run.ps1`. After starting the application server, run

```sh
/boot/damagebench long
/boot/drawbench long
/boot/layoutbench 50 long
```

The same dynamically linked i686 clients ran on baseline `b57d65780` and
the changed Release images. QEMU used TCG and qemu32. Hyper-V used a
Generation 1 guest on the Xeon E5-2697A v4. Both used two CPUs and 512 MiB.
Each session started on a fresh boot with a four-second wait for the
server. The QEMU helper waits for input initialization instead.

- Each `damage` batch performs 64 changes on a visible 640×420 view,
  with a separate `Window::Sync()` after each change. Hyper-V uses 512.
  The rows cover changing the pen colour, drawing a vertical caret,
  typing a character, selecting text, updating a small control and
  icon, scrolling by one line and drawing a full bitmap.
- `overlap` covers the right half with another window. `busy` adds 120
  controls to that window. Both draw the caret in the uncovered part.
  These simulate terminal and editor operations. They do not measure
  keystrokes or complete application sessions.
- `draw`, `resize50` and `layout` repeat the [Stage 2B controls](renderer-batching.md#manual-measurements).
  The drawing rows begin at the 4×4 fill. The layout rows begin at
  the 50-control resize.

The table reports median milliseconds per batch before → after, with
percentage changes in elapsed time. Lower is better. Compare within each
column. Each boot discards round zero and measures seven rounds.
The first comparisons exceeded 5% for selection, moving with redraw and
nested layout on QEMU i686, typing and small controls on QEMU SSE2, and
invalidation on Hyper-V i686. For those three configurations we ran two
more fresh boot pairs with the order varied. Each of those columns pools
21 timings per workload. Hyper-V SSE2 uses seven.

| Workload | QEMU i686 | QEMU SSE2 | Hyper-V i686 | Hyper-V SSE2 |
|---|---:|---:|---:|---:|
| State only | 9.833 → 8.990 (-8.6%) | 9.928 → 9.015 (-9.2%) | 2.996 → 2.997 (0.0%) | 2.992 → 2.981 (-0.4%) |
| Caret | 13.973 → 13.951 (-0.2%) | 14.008 → 13.991 (-0.1%) | 3.992 → 4.001 (+0.2%) | 4.000 → 4.001 (0.0%) |
| Typing | 16.945 → 16.996 (+0.3%) | 16.410 → 16.199 (-1.3%) | 4.019 → 4.002 (-0.4%) | 4.001 → 4.002 (0.0%) |
| Selection | 18.011 → 18.007 (0.0%) | 19.006 → 18.393 (-3.2%) | 5.068 → 5.993 (+18.3%) | 6.002 → 6.002 (0.0%) |
| Small control | 14.555 → 14.029 (-3.6%) | 14.981 → 14.047 (-6.2%) | 4.002 → 4.002 (0.0%) | 4.001 → 4.001 (0.0%) |
| Scroll | 76.012 → 77.125 (+1.5%) | 77.249 → 76.317 (-1.2%) | 45.121 → 45.024 (-0.2%) | 45.998 → 45.024 (-2.1%) |
| Full bitmap | 73.012 → 72.253 (-1.0%) | 75.489 → 73.534 (-2.6%) | 52.019 → 52.010 (0.0%) | 53.014 → 51.981 (-1.9%) |
| Partly covered | 13.971 → 13.385 (-4.2%) | 14.050 → 13.932 (-0.8%) | 3.989 → 3.984 (-0.1%) | 4.002 → 3.987 (-0.4%) |
| Busy caret | 16.013 → 13.053 (-18.5%) | 16.417 → 13.882 (-15.4%) | 4.981 → 4.000 (-19.7%) | 4.992 → 3.977 (-20.3%) |
| Busy state | 11.818 → 8.996 (-23.9%) | 12.003 → 8.995 (-25.1%) | 4.002 → 3.002 (-25.0%) | 4.013 → 3.002 (-25.2%) |
| Fill 4x4 | 73.647 → 76.175 (+3.4%) | 76.125 → 78.221 (+2.8%) | 35.011 → 35.022 (0.0%) | 32.991 → 33.006 (0.0%) |
| Copy 16x16 | 56.883 → 58.404 (+2.7%) | 60.239 → 56.183 (-6.7%) | 42.014 → 42.018 (0.0%) | 40.011 → 39.997 (0.0%) |
| Copy 512x384 | 55.980 → 56.139 (+0.3%) | 56.962 → 57.009 (+0.1%) | 68.050 → 69.031 (+1.4%) | 69.020 → 69.019 (0.0%) |
| Move and redraw | 208.429 → 213.980 (+2.7%) | 208.163 → 209.096 (+0.4%) | 169.081 → 166.070 (-1.8%) | 166.061 → 166.058 (0.0%) |
| Resize 50 | 87.776 → 87.993 (+0.2%) | 83.879 → 83.211 (-0.8%) | 45.008 → 44.994 (0.0%) | 42.980 → 42.006 (-2.3%) |
| Sibling moves | 81.987 → 82.175 (+0.2%) | 75.984 → 77.129 (+1.5%) | 43.020 → 43.030 (0.0%) | 41.011 → 40.011 (-2.4%) |
| Nested layout | 56.206 → 57.085 (+1.6%) | 55.009 → 53.072 (-3.5%) | 23.014 → 23.012 (0.0%) | 23.005 → 23.007 (0.0%) |
| Invalidation | 23.377 → 24.046 (+2.9%) | 22.078 → 22.032 (-0.2%) | 10.018 → 10.642 (+6.2%) | 10.001 → 10.017 (+0.2%) |
| Group hide/show | 8.083 → 8.189 (+1.3%) | 8.030 → 8.010 (-0.2%) | 3.999 → 3.987 (-0.3%) | 4.001 → 3.039 (-24.0%) |
| Moves with fills | 136.762 → 137.996 (+0.9%) | 130.650 → 129.022 (-1.2%) | 76.023 → 76.041 (0.0%) | 72.022 → 70.024 (-2.8%) |

### Hyper-V i686 recheck

After pooling, selecting text and invalidating controls still differed by
less than one millisecond each, above 5% of the short baseline. We repeated
each loop with 16 times the work on a fresh pair of boots, changed image
first. The selection batch used 8,192 iterations and invalidation used
2,560 groups of 100. All sync points stayed in place. The seven-round
medians below resolve sustained throughput better. Short-batch variability
remains.

| Workload | Before, ms | After, ms | Change |
|---|---:|---:|---:|
| Selection | 88.031 | 86.036 | -2.3% |
| Invalidation | 164.033 | 165.097 | +0.6% |

## Verification and stopping point

Run the following on each Release tree. The layout check sends a
state-only packet and then draws a reversed, clipped caret and horizontal
line in a sibling view. It checks both lines, adjacent pixels and a
transparent button repaint in default and single-buffered windows.

```sh
ctest --test-dir BUILD -R '^(layout|renderer|window|bitmap_access|crowd|desktop|aterm|dock|aedit|user_instructions)_test$' --output-on-failure
```

All ten checks passed on QEMU for both Release builds. The layout and
renderer tests also passed on SSE2 Debug with tracing switched off.
On Hyper-V the layout pixel test ran in both Release profiles. For the
screen check a separate test client used the same layout source and called
the two button handlers under their window locks. Both guest screenshots
showed the clipped lines, adjacent background and green repaints. QEMU
exercised actual mouse input. A separate QEMU client on each Release
build also compared every pixel on RGB565 and RGB32 bitmaps after
clipped vertical and horizontal lines, a diagonal inside the clip and
one crossing it.

The manual QEMU helper completed all eight rounds. The two Release
appservers remained 471,704 bytes each. The toolkit and
ISO byte counts were unchanged in both builds. The Debug counters add
no code or storage to Release.

The clearest consistent gain is avoiding work proportional to the number
of unrelated views. A caret in a simple window took about the same time.
Stop general renderer tuning here. Use [graphics follow-ups](graphics-follow-ups.md)
for workload-driven work on video, games and future display drivers.
