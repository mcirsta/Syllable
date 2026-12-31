# Stage 2C. Bitmap scaling

`Layer::DrawBitMap` calculates the 16.16 sampling steps once from the full
source and destination. Each clip starts at its offset on that same grid.
This preserves the existing rounding even at fractional ratios. An image
drawn in tiles must match one drawn in full. Unscaled images continue
through `BltBitmap`. The client protocol and the toolkit's higher quality
Lanczos resizer are unchanged.

The old appserver generated row instructions in a 16 KiB writable,
executable mapping. A single lock serialized these copies across clients.
The new code uses ordinary C++ and the existing per-bitmap driver hooks.
It has no shared row buffer or allocation per draw. The MMX conversions,
glyphs and blending for unscaled drawing remain available.

- Opaque draws sample the requested pixels directly. A vertical resize can
  use the existing row copier. Repeated rows in RAM can use the completed
  destination row, including after a colour conversion. This optimization
  skips screen, video and in-place rasters.
- For 2× and 4× horizontal enlargement, copy a partial run at the left
  edge, expand whole groups and finish the tail. The existing CPU dispatch
  selects SSE2 for full groups of 32-bit pixels on capable machines. The
  fallback also works without MMX.
- Half-size draws take every other pixel. The general loop indexes the
  source directly from the fixed-point position. Neither loop has to
  visit discarded pixels.
- Scaled blends preserve destination alpha and retain the existing
  transparent and opaque endpoints, including five-bit alpha for RGB565.
  In-place operations preserve the old forward sampling order, including
  a sample used more than once. They do not take a snapshot of the image.

## Reproducing the checks

Run `ctest --test-dir BUILD -R '^(renderer|layout|aview)_test$'`. The
renderer test compares full destination pages against expected pixels,
including short and misaligned rows ending at guard pages. It also checks
the actual application server through shared bitmaps with different pitches.
It draws whole and checkerboard-clipped images, varies source offsets and
destination origins, exercises single-pixel and fractional sizes and checks
alpha, conversion, padding and in-place writes. AView exercises scrolling,
zoom and repainting.

Both Release profiles passed the QEMU renderer, layout, bitmap access,
window, desktop, AView and instruction checks. SSE2 Debug also passed the
renderer test. Hyper-V ran the renderer
test on both profiles. The same shared-bitmap comparisons passed against
the original i686 appserver. The new i686 release also passed the renderer
test on QEMU Pentium II with MMX and FXSR disabled, standard Pentium II
and Pentium III. These CPU checks exercise the fallback on emulated hardware.

For timings, build the release disk images first and run manually from
the source tree. The optional second argument selects a fixed client build.

```sh
sh tools/benchmark-scale.sh ~/build-i686
sh tools/benchmark-scale.sh ~/build-sse2 ~/build-i686
```

The script saves the raw rounds under the build directory. Neither
`scalebench` nor `drawbench` is part of the default build or a CTest test.
For Hyper-V add the same binaries to the AFS root of a text-mode disk
copy, convert to a fixed VHD and use `tools/hyperv-run.ps1` with two CPUs.
After starting the appserver, run `/boot/scalebench long` followed by
`/boot/drawbench long`.

## Measurements

Baseline 727e387aa and the new server ran the same dynamically linked i686
clients on each OS profile. Each VM used two CPUs and 512 MiB. QEMU used
TCG and qemu32. Hyper-V used Generation 1. Each timing session started
on a fresh text-mode boot and waited four seconds after starting the
appserver. The manual QEMU helper waits for input initialization instead.
The first i686 QEMU capture ended during the shell exit marker after all
timed rows had arrived. The table shows median milliseconds per batch before → after, with the
change in elapsed time. Each case had one warm-up and seven timed rounds.
Compare within columns. The Hyper-V runs used 16 times the scaling work
and 10 times the drawing control work per batch.

The scaling client times `DrawBitmap` calls through the final `Sync` on
offscreen bitmaps. These measurements include client and server processing.
They exclude decoding, presentation to the monitor and input latency.

- `zoom` measures two 2× draws and two 4× draws to 1280×720, eight half-size
  draws from 1280×720, one 720p to 1080p draw, four reductions to 853×479,
  two vertical stretches from 1280×360 and four 640×360 to 960×540 draws
  clipped to 16 strips of 48 pixels each.
- `convert` measures four draws each, in table order. These use 640×360
  to 960×540 except for packing to RGB565, which starts at 1280×720.
- `pair` measures wall time for two independent processes, each drawing
  four 640×360 to 960×540 copies. Pipes synchronize start and completion.
- `draw` repeats the four unscaled [Stage 2B](renderer-batching.md) controls.

| Operation | QEMU i686 | QEMU SSE2 | Hyper-V i686 | Hyper-V SSE2 |
|---|---:|---:|---:|---:|
| 2× enlargement | 22.046 → 5.605 (-74.6%) | 21.040 → 5.565 (-73.6%) | 14.997 → 7.971 (-46.8%) | 15.980 → 7.992 (-50.0%) |
| 4× enlargement | 18.035 → 5.001 (-72.3%) | 18.062 → 5.008 (-72.3%) | 12.010 → 7.002 (-41.7%) | 13.006 → 7.005 (-46.1%) |
| Half size | 74.973 → 6.000 (-92.0%) | 73.703 → 7.515 (-89.8%) | 31.019 → 16.012 (-48.4%) | 31.020 → 16.010 (-48.4%) |
| 720p to 1080p | 22.566 → 7.499 (-66.8%) | 21.697 → 7.428 (-65.8%) | 18.013 → 12.010 (-33.3%) | 19.011 → 12.009 (-36.8%) |
| 720p to 853×479 | 45.109 → 6.479 (-85.6%) | 44.075 → 6.961 (-84.2%) | 23.015 → 13.008 (-43.5%) | 23.008 → 13.009 (-43.5%) |
| Vertical only | 30.000 → 5.506 (-81.6%) | 31.005 → 5.505 (-82.2%) | 20.013 → 8.006 (-60.0%) | 20.014 → 8.007 (-60.0%) |
| 16 strips | 29.034 → 11.050 (-61.9%) | 26.430 → 11.996 (-54.6%) | 23.030 → 22.018 (-4.4%) | 24.012 → 22.007 (-8.3%) |
| RGB565 copy | 33.034 → 5.970 (-81.9%) | 32.819 → 6.000 (-81.7%) | 18.964 → 10.007 (-47.2%) | 18.980 → 10.981 (-42.1%) |
| RGB565 to 32-bit | 47.866 → 34.168 (-28.6%) | 51.145 → 34.005 (-33.5%) | 81.054 → 59.049 (-27.1%) | 92.056 → 58.041 (-37.0%) |
| 32-bit to RGB565 | 31.993 → 16.972 (-47.0%) | 33.999 → 17.013 (-50.0%) | 61.041 → 51.038 (-16.4%) | 62.038 → 51.040 (-17.7%) |
| Alpha blend | 59.411 → 49.135 (-17.3%) | 60.136 → 49.214 (-18.2%) | 130.087 → 115.085 (-11.5%) | 130.078 → 114.081 (-12.3%) |
| Two clients | 71.974 → 7.994 (-88.9%) | 70.534 → 10.179 (-85.6%) | 37.998 → 13.976 (-63.2%) | 38.972 → 12.988 (-66.7%) |
| Fill 4×4 | 78.147 → 76.680 (-1.9%) | 75.404 → 73.273 (-2.8%) | 35.025 → 35.027 (0.0%) | 32.019 → 31.996 (-0.1%) |
| Copy 16×16 | 59.980 → 60.606 (+1.0%) | 64.037 → 60.969 (-4.8%) | 41.012 → 42.008 (+2.4%) | 39.021 → 40.023 (+2.6%) |
| Copy 512×384 | 66.020 → 56.156 (-14.9%) | 55.062 → 56.047 (+1.8%) | 71.046 → 70.053 (-1.4%) | 70.043 → 71.054 (+1.4%) |
| Move and redraw | 213.968 → 209.430 (-2.1%) | 211.928 → 207.946 (-1.9%) | 170.090 → 171.113 (+0.6%) | 164.115 → 167.122 (+1.8%) |

During tuning, an explicit SSE2 half-size loop took about 14 ms on QEMU
i686, compared with 6 ms for the final unrolled loop. On Hyper-V it took
14 ms versus 16 ms. We kept the simpler unrolled loop across both profiles.
The first SSE2 release build also took 37.05 ms for RGB565 packing on QEMU,
up from 34.00 ms. Keeping indexed loads scalar brought that down to 17.01 ms.
SSE2 does not have a gather instruction. Dedicated SSE2 expansion remains
useful for contiguous 2× and 4× runs.

The i686 server and ISO sizes were unchanged. The SSE2 server grew from
475,800 to 479,896 bytes (+0.86%) and its ISO grew by 4,096 bytes.
Both toolkit sizes were unchanged. Physical graphics hardware, end-to-end
16-bit display modes and sustained video frame rates remain unmeasured.
