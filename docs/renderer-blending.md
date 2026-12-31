# Stage 2D. Blending and text

The application server uses the existing runtime CPU selection in both
32-bit builds. An i686 image on an SSE2 machine can use the same accelerated
loops as an SSE2 image. No new instructions are required to boot or run
either build. The toolkit, driver interface and drawing protocol are unchanged.

## Pixel operations

- SSE2 processes four pixels at a time for 32-bit alpha fills, unscaled
  bitmap blends between distinct rasters and glyphs drawn with `DM_OVER`.
  Complete groups can skip transparent pixels or copy fully covered ones.
  A scalar tail handles the last one to three pixels. Narrow rows, in-place
  bitmap blends and older processors keep the existing MMX or scalar paths.
- Partial coverage retains destination alpha and the historical division
  by 256. At full coverage RGB comes directly from the source. Destination
  alpha survives unless the target specifies `NO_ALPHA_CHANNEL`, in which
  case full coverage writes 255. Zero coverage leaves the pixel alone.
- `DM_BLEND` text writes a coloured mask, including zero coverage. It packs
  RGB once and scales the pen alpha by coverage divided by 255. An opaque
  pen can use coverage directly.
- `DM_COPY` text skips empty groups of four mask bytes on 32-bit targets.
  Each layer now allocates one packed 256-entry palette on its first copy
  text draw. The old layer always contained two tables. A draw reuses the
  palette when foreground, background and pixel format match. If allocation
  fails, a 1 KiB stack buffer supplies the table for the current draw.
  Incremental integer interpolation preserves truncation towards zero on
  both rising and falling channels. Full coverage takes the pen alpha.
  New layers explicitly initialize the default foreground and background
  alpha to 255. Previously only the RGB fields were initialized.
- Plain and formatted strings share glyph placement and clipping. For
  fragmented regions the server rejects disjoint rectangles before calling
  the driver. Plain ASCII bypasses multibyte decoding. Each font face keeps
  95 printable ASCII indices (190 bytes) under the existing font lock.
  A missing glyph is representable. Large indices and other characters
  still use FreeType directly. The face keeps its charmap for its lifetime.
  The existing glyph cache and lock scope are unchanged.

## Reproducing the measurements

Build both Release disk images following [CPU builds](cpu-builds.md).
Run the following commands at the repository root.

```sh
sh tools/benchmark-blend.sh ~/build-i686
sh tools/benchmark-blend.sh ~/build-sse2 ~/build-i686
```

The optional second argument selects the client build. The helper prints
the directory containing the raw rounds. All three timing programs are
manual targets excluded from the default build and CTest. Correctness
checks remain in `renderer_test`.

For Hyper-V, copy the same three clients into the AFS root of a text-mode
disk copy. Convert it to a fixed VHD and use `tools/hyperv-run.ps1`. Start
the application server, wait four seconds, then run these commands.

```sh
/boot/blendbench long
/boot/scalebench long
/boot/drawbench long
```

## Results

Baseline `fa2d2921e` and the changed server ran identical dynamically linked
i686 clients. Both guests used two CPUs and 512 MiB. QEMU used TCG with
`qemu32`. Hyper-V used Generation 1 on a Xeon E5-2697A v4. Each timing run
used a fresh text-mode boot and a four-second wait for the server. The
manual QEMU helper waits for input initialization instead.

The table gives median milliseconds per batch before → after and the
percentage change in elapsed time. Lower is better. Compare within a
column. Hyper-V uses 12 times the blending and text work, 16 times the
scaling work and 10 times the drawing work. These are offscreen operations
through the final `Sync()`, including client and server overhead. They
exclude decoding, physical display refresh and input latency.

- `alpha` times 32 fills at each of three alpha values, then 32 mixed
  and 32 binary-alpha bitmap draws, all 256×192. Next come 800 draws of
  a 32×32 antialiased icon and 1,200 translucent 40×16 controls.
- `text` times 300 terminal lines in each drawing mode, 700 short labels
  with fixed, repeated or alternating foreground colours, 400 formatted
  menu labels with an underline and 300 terminal lines through 16 strips.
- `duet` measures wall time for two processes drawing 300 lines each on
  separate bitmaps, including pipe synchronization.
- The remaining rows repeat the [Stage 2C controls](renderer-scaling.md#measurements)
  in the same order. `zoom` starts at 2× enlargement, `convert` at RGB565
  copy, `pair` at two scaling clients and `draw` at the 4×4 fill.

Each boot discarded one warm-up and recorded seven timed rounds. Several
short operations differed by more than 5% on the first pass. We repeated
both builds on both VMs twice with the order varied. The table pools all
21 timed rounds per cell. Transparent fills now take less than one clock
tick in many samples, so a percentage would be misleading.

| Operation | QEMU i686 | QEMU SSE2 | Hyper-V i686 | Hyper-V SSE2 |
|---|---:|---:|---:|---:|
| Transparent fill | 51.118 → <1 | 50.968 → <1 | 25.008 → <1 | 24.982 → <1 |
| Fill at alpha 127 | 50.617 → 19.019 (-62.4%) | 50.083 → 19.006 (-62.1%) | 25.012 → 12.974 (-48.1%) | 25.007 → 13.003 (-48.0%) |
| Opaque fill | 7.855 → 4.997 (-36.4%) | 4.997 → 5.332 (+6.7%) | 12.004 → 6.003 (-50.0%) | 6.002 → 6.003 (0.0%) |
| Mixed alpha | 102.908 → 51.087 (-50.4%) | 97.568 → 49.978 (-48.8%) | 54.025 → 22.046 (-59.2%) | 53.102 → 22.009 (-58.6%) |
| Binary alpha | 26.062 → 16.414 (-37.0%) | 23.062 → 16.207 (-29.7%) | 41.023 → 8.003 (-80.5%) | 41.016 → 8.004 (-80.5%) |
| Icons | 22.928 → 17.984 (-21.6%) | 22.016 → 17.042 (-22.6%) | 21.031 → 8.003 (-61.9%) | 21.076 → 8.002 (-62.0%) |
| Small controls | 29.107 → 12.975 (-55.4%) | 28.994 → 12.008 (-58.6%) | 15.008 → 8.003 (-46.7%) | 15.005 → 8.003 (-46.7%) |
| Terminal copy | 26.376 → 19.727 (-25.2%) | 27.053 → 20.051 (-25.9%) | 21.011 → 14.998 (-28.6%) | 21.004 → 14.990 (-28.6%) |
| Terminal over | 41.035 → 29.316 (-28.6%) | 43.083 → 30.019 (-30.3%) | 28.013 → 23.006 (-17.9%) | 28.010 → 23.010 (-17.9%) |
| Terminal mask | 24.982 → 18.267 (-26.9%) | 29.037 → 20.597 (-29.1%) | 26.013 → 19.036 (-26.8%) | 26.018 → 21.008 (-19.3%) |
| Fixed label | 12.025 → 9.022 (-25.0%) | 11.621 → 10.010 (-13.9%) | 9.004 → 6.002 (-33.3%) | 8.015 → 6.001 (-25.1%) |
| Same colour | 17.948 → 9.307 (-48.1%) | 31.097 → 10.027 (-67.8%) | 18.009 → 6.003 (-66.7%) | 22.008 → 6.003 (-72.7%) |
| Changing colour | 17.562 → 11.306 (-35.6%) | 31.037 → 13.030 (-58.0%) | 18.008 → 10.004 (-44.4%) | 22.008 → 7.004 (-68.2%) |
| Menu text | 16.020 → 12.046 (-24.8%) | 15.341 → 12.499 (-18.5%) | 12.008 → 8.009 (-33.3%) | 12.006 → 8.006 (-33.3%) |
| Clipped text | 61.019 → 21.633 (-64.5%) | 60.163 → 22.059 (-63.3%) | 55.033 → 17.008 (-69.1%) | 49.019 → 17.010 (-65.3%) |
| Two text clients | 59.997 → 43.037 (-28.3%) | 62.421 → 44.366 (-28.9%) | 44.027 → 32.001 (-27.3%) | 43.011 → 31.987 (-25.6%) |
| 2× enlargement | 5.063 → 5.601 (+10.6%) | 5.411 → 5.547 (+2.5%) | 7.993 → 7.989 (-0.1%) | 8.001 → 7.990 (-0.1%) |
| 4× enlargement | 4.996 → 5.003 (+0.1%) | 5.017 → 5.008 (-0.2%) | 7.003 → 7.002 (0.0%) | 7.003 → 7.003 (0.0%) |
| Half size | 6.031 → 6.010 (-0.3%) | 6.016 → 6.015 (0.0%) | 17.008 → 17.007 (0.0%) | 16.008 → 17.002 (+6.2%) |
| 720p to 1080p | 7.807 → 7.531 (-3.5%) | 7.359 → 7.799 (+6.0%) | 12.008 → 12.006 (0.0%) | 12.005 → 12.008 (0.0%) |
| 720p to 853×479 | 6.966 → 7.001 (+0.5%) | 6.974 → 7.001 (+0.4%) | 13.009 → 13.008 (0.0%) | 13.009 → 14.004 (+7.6%) |
| Vertical only | 5.205 → 5.013 (-3.7%) | 5.398 → 5.036 (-6.7%) | 8.175 → 8.008 (-2.0%) | 8.005 → 8.005 (0.0%) |
| Scaled through 16 strips | 11.749 → 11.076 (-5.7%) | 11.221 → 11.048 (-1.5%) | 23.009 → 23.006 (0.0%) | 22.007 → 23.005 (+4.5%) |
| RGB565 copy | 6.030 → 5.999 (-0.5%) | 6.045 → 6.065 (+0.3%) | 10.011 → 10.002 (-0.1%) | 10.945 → 10.846 (-0.9%) |
| RGB565 to 32-bit | 34.055 → 33.098 (-2.8%) | 34.068 → 34.990 (+2.7%) | 59.533 → 60.016 (+0.8%) | 58.020 → 58.021 (0.0%) |
| 32-bit to RGB565 | 17.013 → 16.997 (-0.1%) | 17.037 → 17.016 (-0.1%) | 51.030 → 51.029 (0.0%) | 51.018 → 51.018 (0.0%) |
| Scaled alpha blend | 49.963 → 48.004 (-3.9%) | 48.950 → 50.184 (+2.5%) | 115.061 → 115.050 (0.0%) | 115.034 → 115.030 (0.0%) |
| Two scaling clients | 8.840 → 8.027 (-9.2%) | 9.034 → 9.002 (-0.4%) | 13.974 → 13.986 (+0.1%) | 13.969 → 13.981 (+0.1%) |
| Fill 4×4 | 77.135 → 72.295 (-6.3%) | 79.116 → 73.674 (-6.9%) | 34.999 → 35.016 (0.0%) | 32.006 → 32.008 (0.0%) |
| Copy 16×16 | 63.788 → 56.018 (-12.2%) | 65.374 → 59.669 (-8.7%) | 42.022 → 42.011 (0.0%) | 40.016 → 39.033 (-2.5%) |
| Copy 512×384 | 55.045 → 55.147 (+0.2%) | 57.644 → 55.985 (-2.9%) | 69.034 → 69.596 (+0.8%) | 69.047 → 68.041 (-1.5%) |
| Move and redraw | 208.986 → 205.996 (-1.4%) | 210.658 → 203.493 (-3.4%) | 169.106 → 169.074 (0.0%) | 164.109 → 163.105 (-0.6%) |

### Longer checks

Five short comparisons exceeded 5% after pooling. Each difference was
less than a millisecond. To resolve these, a separate client repeated the
same draw loops more times before each sync. QEMU used 32 times the
regular batch size and Hyper-V used eight times its long batch size.
The table below gives the median of seven timed batches after a warm-up.

| VM and profile | Operation | Short change | Longer batch, ms | Longer change |
|---|---|---:|---:|---:|
| QEMU i686 | 2× enlargement | +10.6% | 175.469 → 171.500 | −2.3% |
| QEMU SSE2 | Opaque fill | +6.7% | 157.479 → 163.323 | +3.7% |
| QEMU SSE2 | 720p to 1080p | +6.0% | 262.959 → 249.542 | −5.1% |
| Hyper-V SSE2 | Half size | +6.2% | 131.014 → 128.030 | −2.3% |
| Hyper-V SSE2 | 720p to 853×479 | +7.6% | 107.038 → 104.072 | −2.8% |

All five longer measurements fell within the 5% budget. They better
resolve sustained throughput. The uncertainty for individual short
draws remains. The guest measurements do not establish physical display
performance or the speed of a specific CPU.

The companion Hyper-V i686 check also measured half size, vertical
stretch and 4× enlargement in longer batches. One boot pair gave +5.4%,
+6.2% and +5.6% respectively, despite the shorter batches staying within
budget. With two more pairs in varied order, the pooled 21-sample medians
were 131.856 → 135.010 (+2.4%) for half size, 67.033 → 69.028 (+3.0%) for
vertical stretch and 56.028 → 58.020 (+3.6%) for 4× enlargement. All times are in
milliseconds.

## Memory and size

The `ram 0` row records the increase in system-wide used KiB after attaching
16 rows of 32 cells to one view, first empty and then with a letter drawn
in every cell. Each column gives the median of three fresh boots relative
to the same pre-attachment reading. This includes client and server
allocations, allocator overhead and any other activity in the guest.

| Additional views | QEMU i686 | QEMU SSE2 | Hyper-V i686 | Hyper-V SSE2 |
|---|---:|---:|---:|---:|
| 528 empty | 1916 → 836 | 1912 → 836 | 1912 → 836 | 1912 → 836 |
| 512 drawing text | 1936 → 1456 | 1932 → 1460 | 1932 → 1460 | 1932 → 1460 |

| Release bytes | i686 | SSE2 |
|---|---:|---:|
| Appserver | 463,512 → 471,704 | 479,896 → 471,704 |
| libsyllable | 1,615,428 unchanged | 1,611,332 unchanged |
| ISO | 26,298,368 → 26,306,560 | 26,703,872 → 26,695,680 |

The extra space for the i686 server is 1.8%. Even with text on every
cell, the guest used about 0.46 MiB less memory for the view tree.

## Verification

Run the following command on each Release tree.

```sh
ctest --test-dir BUILD -R '^(renderer|layout|bitmap_access|window|desktop|aterm|dock|aedit|crowd|user_instructions)_test$' --output-on-failure
```

The renderer checks complete pages with inaccessible neighbours, padded
rows, unaligned vector starts, scalar tails, both destination-alpha modes
and all 256 alpha and coverage values. The shared-bitmap tests capture
actual glyph coverage and check the three drawing modes, including
foreground changes, RGB565 background changes, clipping, accented Latin
text, underlines and selected tabs. A full draw must agree with the same
content drawn through complementary strips.

All ten checks passed on QEMU for both Release builds. The screen and
input tests ran on QEMU. Hyper-V covered offscreen rendering.

The Release renderer passed the shared-bitmap checks against the old
server and the new one on QEMU and Hyper-V. The new image passed on
both profiles. The QEMU SSE2 Debug renderer passed as well. The i686
build also passed on QEMU with MMX and FXSR disabled on a Pentium II,
on a standard Pentium II and on a Pentium III. In these
three boots the renderer reported the fallback path. The MMX tests
also check that the x87 stack is usable again after each operation.

## Font lock

For a diagnostic run, configure a Debug build with
`-DSYLLABLE_RENDER_STATS=ON`, start the server with stderr redirected
to a file and run `/boot/blendbench` once. Each dispatch thread reports
the accumulated acquisition time and total time from before locking to
after unlocking for every 256 plain strings. Partial groups at exit are
omitted. The option is off by default. Release timings exclude tracing.

For each thread, sum `wait_us` and divide by the sum of `total_us`.
The peer issues 300 plain strings per round. Each of the primary thread's
eight rounds issues 3,600 plain strings. The last 300 are concurrent.
The single-client calculation uses only complete groups outside those
intervals and excludes the memory test at the end.

On QEMU SSE2 Debug the peer draws only during the two-client test.
For nine complete groups (2,304 lines) it spent 1.338 s acquiring the
lock out of 2.708 s total, or 49.4%. In the primary thread, 95 groups
entirely outside the two-client intervals spent 0.986 s of 7.611 s
acquiring it, or 13.0%. The primary thread draws a mix of labels and
lines. These measurements include lock overhead, timer overhead and
scheduling delays. They support investigating contention on physical
hardware before changing the lifetime of a glyph or releasing the lock
during drawing.
