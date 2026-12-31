# Stage 2A. Opaque software drawing

The application server selects an implementation when it initializes the
display driver. SSE2 requires the reported SSE, SSE2 and FXSAVE bits. The
fallback uses a C++ fill and musl row copies. This stage covers opaque
rectangles. [Scaling](renderer-scaling.md) and [blending and text](renderer-blending.md)
now share the CPU selection. The SSE2 edition can use SSE2 throughout the desktop.
The [i686 edition](cpu-stage3.md) can also run without MMX or SSE. The display
plugins, client API and framebuffer policy are unchanged.

The old scalar reverse copy could change the pixel before a rightward move.
With a two-pixel copy from position 2 to 3, positions 2 through 4 held
`1 2 4` instead of `2 2 3` on both guests when the scalar path was forced.
The new routines work in bytes for 8, 16 and 32-bit copies. A downward move
starts on the last row. Rightward overlap on one row copies from the right.

Run `ctest -R renderer_test` in the build tree. The test compares whole
pages with guard pages on both sides. It exercises varying widths, pitch,
alignment and overlap through both implementations on an SSE2 guest. It
also checks a clipped fill, a clipped copy and a rightward move through
the application server on a shared RGB32 bitmap.

## Measurements

Release against `0110b6dd6`, two CPUs and 512 MiB. Lower times are better.
Use `sh tools/benchmark-renderer.sh ~/build-kernel` for operations in RAM
and `sh tools/benchmark-drawing.sh ~/build-kernel 6` for the desktop workload.
The first uses different row pitches, including a destination offset by one
pixel for the 511-pixel copy. The old comparison used the MMX helpers from
the original source in the same timing loop. The other implementations are
available in the guest benchmark. The musl column uses the scalar fill.

For Hyper-V, put `renderer` and `drawbench` on a text-mode disk and boot
with `tools/hyperv-run.ps1`. Run `/boot/renderer 512` before starting the
application server, then run `/boot/drawbench` three times. Discard round
zero of each invocation. The desktop uses 1280 by 800 on QEMU standard VGA
and 1024 by 768 on Hyper-V Generation 1 synthetic video.

### QEMU

RAM operations, median milliseconds for 32 rectangles of 512 by 384
unless noted, seven timed samples each.

| Workload | Original MMX | Plain C++ | musl | SSE2 |
| --- | ---: | ---: | ---: | ---: |
| Fill | 11.045 | 15.010 | 14.007 | 5.711 |
| Copy | 22.135 | 32.027 | 25.003 | 17.023 |
| Copy 511 pixels per row | 23.130 | 32.089 | 24.617 | 18.965 |
| Shift right one pixel | 21.018 | 27.093 | 91.274 | 16.034 |
| Shift down one row | 20.022 | 27.094 | 24.986 | 15.036 |

Application server, six boots per build with the same client, 42 timed
samples per operation. These timings include command processing and sync.

| Batch | Before | Stage 2A | Change |
| --- | ---: | ---: | ---: |
| 20,000 fills of 4 by 4 | 81.084 ms | 75.989 ms | −6.28% |
| 10,000 copies of 16 by 16 | 66.454 ms | 59.084 ms | −11.09% |
| 100 copies of 512 by 384 | 80.979 ms | 65.827 ms | −18.71% |
| 80 moves with redraw | 253.848 ms | 228.389 ms | −10.03% |

Median guest memory growth during server startup went from 8,790 to
8,808 KiB including caches. Median programs completed by the crowd test
went from 37 to 36. The installed appserver shrank from 475,800 to
471,704 bytes. Libsyllable stayed at 1,611,332 bytes.

### Hyper-V

Three boots per build in before/after, after/before, before/after order.
The RAM table gives median milliseconds for 512 rectangles per batch,
21 timed samples per implementation.

| Workload | Original MMX | Plain C++ | musl | SSE2 |
| --- | ---: | ---: | ---: | ---: |
| Fill | 21.544 | 39.004 | 39.971 | 20.971 |
| Copy | 33.017 | 47.032 | 30.476 | 33.006 |
| Copy 511 pixels per row | 33.020 | 47.028 | 31.021 | 32.019 |
| Shift right one pixel | 27.015 | 46.028 | 150.090 | 26.015 |
| Shift down one row | 29.017 | 46.028 | 24.015 | 22.014 |

Application server, 63 timed samples per operation and build.

| Batch | Before | Stage 2A | Change |
| --- | ---: | ---: | ---: |
| 20,000 fills of 4 by 4 | 3.971 ms | 3.985 ms | +0.35% |
| 10,000 copies of 16 by 16 | 4.003 ms | 4.002 ms | −0.02% |
| 100 copies of 512 by 384 | 7.006 ms | 7.006 ms | 0.00% |
| 80 moves with redraw | 19.013 ms | 16.014 ms | −15.77% |

Musl won the isolated Hyper-V RAM copy. SSE2 was faster for both shifts
and for QEMU copies. Keep one SSE2 path for now. The end-to-end gain on
Hyper-V is in moves. Treat small changes near a clock tick as noise.
Physical video memory bandwidth remains unmeasured.
