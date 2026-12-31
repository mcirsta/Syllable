# Stage 2F. Concurrent text drawing

The global font lock used to serialize plain text drawing across all
windows, including pixel writes. A cold glyph still needs protection for the shared
FreeType face and the glyph table. Once populated, a glyph owns its raster
and remains unchanged until its instance is destroyed or reconfigured.

`Layer::DrawString` takes one reference under the lock for the entire
string. It resolves up to 64 glyphs at a time under the lock and releases
it for clipping and drawing. The next batch uses that same instance even
if the client changes font between batches. `FontNode` can reconfigure
only an unshared instance of a live face. Otherwise it acquires a
replacement before releasing the old one. This also keeps a face alive
through the handover after a font directory rescan.

The instance map has raw pointers. The last reference must be dropped
under the same lock used by a lookup, so a lookup cannot revive an
instance being destroyed. A conditional atomic decrement handles the
common case with another owner. A separate count check followed by a
decrement would race with a concurrent release. Formatted `DrawText`,
font metrics, FreeType, drawing order and the three pixel paths retain
their existing behaviour.

The first version cut offscreen time but increased the Hyper-V two-window
SSE2 median from 43 to 53 ms. Each glyph competed for the screen damage
mutex. The two new internal driver hooks surround just the screen batch.
Hyper-V merges the actual clipped rectangles per drawing thread, then
reports their union once. Empty batches report nothing. Other operations
still report immediately, and the sender still sleeps between reports.
The framebuffer driver uses the empty defaults. Rebuild the appserver
and its video drivers together.

## Measuring contention

Use a Debug build with `-DSYLLABLE_RENDER_STATS=ON`, redirect appserver
stderr and run `/boot/fontbench trace` once. For each client count,
run two rounds of 1,024 lines per active client. Group the first 8, next 16 and last 32 lines
beginning with `font thread=`. Divide summed microseconds by the sum of
`total_us` in each group. The trace is off by default.

| QEMU SSE2 Debug | Acquisition before | Acquisition after | Lookup after | Drawing after |
|---|---:|---:|---:|---:|
| One client | 8.2% | 6.6% | 16.6% | 68.8% |
| Two clients | 51.9% | 7.8% | 9.5% | 75.6% |
| Four clients | 76.5% | 11.3% | 9.1% | 72.8% |

These are shares of measured call time summed across clients. They include
scheduling and timer overhead. Lookup includes decoding, cache misses and
unlocking. Drawing includes clipping and pen movement. Total also includes
dropping the reference. The old trace combined lookup and drawing.

## Manual Release benchmark

Run `sh tools/benchmark-font.sh BUILD [CLIENT_BUILD]` for QEMU.
`disk_program_fontbench` is an explicit build target outside the normal
image and test suite. For an older server, put the same client in a copy
of its image. On Hyper-V use the same raw disks converted to fixed VHDs,
start appserver and run `/boot/fontbench long` and `/boot/fontbench labels`.
Run `/boot/layoutcheck pixels` separately to verify rendering.

Each guest has two virtual CPUs and 512 MiB. Four processes each own
an RGB32 bitmap and a separate visible, borderless window. Timings
include pipe coordination and the last client's Sync. Round zero warms
the guest. Each active client draws 600 terminal lines, 1,800 short
labels, 600 lines with a different default face per process, or 600
visible lines. The cold case changes point size and synchronizes for
each of eight lines. Clients can share newly populated glyphs in this
case. Hyper-V long mode multiplies these counts by six. The separate
labels run draws 108,000 short labels on one client to resolve changes
smaller than a clock tick in the short test.

The baseline is `d5d43162d` with the same test programs copied into
the guest. Timings are median milliseconds per batch before → after.
Percentages are changes in elapsed time, so lower is better. Discard
round zero on every boot. QEMU TCG (`qemu32`) uses the 15 measured rounds
from three boots of each image, varying the order. The Hyper-V results
use five rounds per image in a separate pass with no concurrent build
or QEMU tests. Compare within each column.

| Work and clients | QEMU i686 | QEMU SSE2 | Hyper-V i686 | Hyper-V SSE2 |
|---|---:|---:|---:|---:|
| Line × 1 | 41.03 → 40.73 (-0.7%) | 39.12 → 36.01 (-8.0%) | 13.98 → 13.98 (0.0%) | 13.98 → 13.00 (-7.0%) |
| Line × 2 | 92.70 → 46.17 (-50.2%) | 100.45 → 44.78 (-55.4%) | 29.99 → 14.99 (-50.0%) | 29.01 → 14.96 (-48.4%) |
| Line × 4 | 191.45 → 108.57 (-43.3%) | 208.35 → 101.86 (-51.1%) | 61.03 → 31.00 (-49.2%) | 60.02 → 29.99 (-50.0%) |
| Label × 1 | 24.97 → 23.09 (-7.5%) | 25.02 → 22.06 (-11.8%) | 7.99 → 7.97 (-0.3%) | 7.96 → 7.96 (-0.1%) |
| Label × 2 | 58.12 → 33.66 (-42.1%) | 70.80 → 34.02 (-51.9%) | 19.02 → 10.99 (-42.2%) | 19.98 → 10.99 (-45.0%) |
| Label × 4 | 214.92 → 73.01 (-66.0%) | 238.21 → 69.46 (-70.8%) | 85.03 → 21.98 (-74.2%) | 85.00 → 21.99 (-74.1%) |
| Mixed faces × 1 | 42.34 → 40.99 (-3.2%) | 45.06 → 37.11 (-17.6%) | 14.01 → 13.01 (-7.2%) | 14.00 → 12.98 (-7.3%) |
| Mixed faces × 2 | 92.20 → 47.06 (-49.0%) | 100.71 → 44.94 (-55.4%) | 30.00 → 14.99 (-50.0%) | 29.97 → 14.99 (-50.0%) |
| Mixed faces × 4 | 191.92 → 104.25 (-45.7%) | 199.50 → 94.95 (-52.4%) | 61.01 → 31.00 (-49.2%) | 61.03 → 30.97 (-49.3%) |
| Screen × 1 | 47.31 → 48.21 (+1.9%) | 52.97 → 49.97 (-5.7%) | 23.98 → 20.95 (-12.6%) | 23.99 → 20.00 (-16.6%) |
| Screen × 2 | 94.95 → 48.98 (-48.4%) | 100.73 → 48.04 (-52.3%) | 44.02 → 21.00 (-52.3%) | 42.99 → 20.11 (-53.2%) |
| Screen × 4 | 210.50 → 94.53 (-55.1%) | 211.84 → 94.23 (-55.5%) | 88.03 → 41.96 (-52.3%) | 87.01 → 39.98 (-54.1%) |
| Cold × 1 | 43.31 → 42.16 (-2.7%) | 44.02 → 41.55 (-5.6%) | 21.05 → 19.01 (-9.7%) | 21.11 → 20.00 (-5.3%) |
| Cold × 2 | 48.05 → 50.60 (+5.3%) | 48.11 → 51.09 (+6.2%) | 23.09 → 22.01 (-4.7%) | 23.98 → 22.99 (-4.1%) |
| Cold × 4 | 53.97 → 53.13 (-1.6%) | 57.99 → 51.49 (-11.2%) | 27.16 → 26.00 (-4.3%) | 27.15 → 24.02 (-11.5%) |
| Long label check | — | — | 74.04 → 74.02 (0.0%) | 73.00 → 73.02 (0.0%) |
| Ready, KiB | 31988 → 32068 | 32200 → 32320 | 34404 → 34456 | 34620 → 34572 |
| End, KiB | 33100 → 32996 | 33200 → 33264 | 35632 → 35648 | 35856 → 35880 |

Two-client line throughput increased by 94–124% on the four VM and
CPU combinations. The largest single-client increase in elapsed time
in the table was 1.9%. These measurements cover plain strings.

The two-client cold case took 5.3–6.2% longer on QEMU. A separate client kept
the same work but ran only one client for warm checks and two for cold,
using the long counts. The first five 48-line cold rounds gave
252.05 → 299.96 ms on i686 and 244.92 → 327.04 ms on SSE2. Individual
rounds varied by over 150 ms. In a separate cold-only run with 20 timed
rounds after warm-up the medians were 297.25 → 292.88 ms on i686 and
324.66 → 301.44 ms on SSE2. Means also decreased, from 318.51 to
301.66 ms and from 326.25 to 305.55 ms respectively. Unlike the warm
case, clients can change size at different times and share different
numbers of glyphs. The short regression did not persist in that check.
Treat cold performance as variable.

A trial held the lock through drawing if any lookup in the batch missed
the cache. The same 20-round check gave 311.55 ms on i686 and 247.69 ms
on SSE2. The two profiles moved in opposite directions, so we kept the
simpler rule of always unlocking before drawing. The VM tests ran on a
shared host. Short-lived scheduling effects can exceed the differences
between cold results.

## Verification and limits

The layout test compares complete clipped RGB32 rasters for a single
159-character string and three shorter draws, including a two-byte Latin
letter at the batch boundary. It checks copy, over and blend modes.
Flushing before a change of size or family lets the drawing and font
requests compete. Each completed string must match one entire reference.
The test also destroys eight bitmap windows with a final draw queued.
It cannot guarantee every scheduling order.

All 11 targeted QEMU Release tests passed on i686 and SSE2. Both
renderer and layout passed on SSE2 Debug with KASAN enabled and tracing off.
The manual QEMU helper completed on i686. Both Release profiles passed
the pixel and teardown checks on Hyper-V. The timing runs on both VMs
exercise visible windows but do not measure host display latency.

```sh
ctest --test-dir BUILD -R '^(appserver|renderer|layout|bitmap_access|window|desktop|aterm|dock|aedit|crowd|user_instructions)_test$' --output-on-failure
```

The batch array takes 256 bytes on the i386 stack. Hyper-V needs a
rectangle and a flag per thread. There is no second glyph cache, new
service, startup work or dependency. The installed Release appserver
was 471,704 bytes before in both profiles. It remains that size on i686
and grew to 475,800 on SSE2 (+0.87%). Both images passed the Release
size limits. RAM samples cover the whole guest, including other services
and file caches.

Keep formatted text and the remaining font lookup lock as they are until
an application demonstrates a bottleneck. A physical multicore machine,
actual display latency and removing a font file during a live rescan
remain untested.
