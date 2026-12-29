# Framebuffer access

The application server draws into the display driver's live mapping. Desktop
queries return the mode only. Clients can write their own shared bitmaps.
Only these client bitmap handles can be submitted to the server by their
owning application. A render packet can target only views of the receiving
window. Consecutive commands for the same view reuse its check in that packet.
The Dock gets a small copy of a published icon on demand.

This protects the display through the graphics API. The kernel still lets
root map physical memory, and ports still lack sender authentication. See
[open items 150 and 167](open-items.md) for limitations and unported users.

See [graphics follow-ups](graphics-follow-ups.md) for deferred work and test plans.

## Drawing measurements

Run `sh tools/benchmark-drawing.sh ~/build-kernel 6` after building Release.
Each boot starts a fresh disk in QEMU i386 with two CPUs, 512 MiB and standard
VGA at 1280 by 800. The benchmark uses the guest monotonic clock and waits for
the server at each batch boundary. The last workload waits at every move.

| Median per batch | Before (0d8c4c6e1) | Private screen | Change |
| --- | ---: | ---: | ---: |
| 20,000 fills of 4 by 4 | 79.95 ms | 81.14 ms | +1.49% |
| 10,000 draws of 16 by 16 | 67.99 ms | 65.57 ms | -3.56% |
| 100 draws of 512 by 384 | 81.95 ms | 80.63 ms | -1.61% |
| 80 moves with redraw | 256.87 ms | 257.56 ms | +0.27% |
| Programs completed by `crowd 8 12` | 33.5 | 34 | +1.49% |
| Guest memory used during server startup | 8,804 KiB | 8,788 KiB | -0.18% |

Both runs used identical client binaries. The four drawing medians use seven
rounds after one warm-up per boot, 42 samples per build. The last two rows
use six samples each. Memory includes guest caches and other system activity.
The appserver and libsyllable files stayed at 475,800 and 1,611,332 bytes.
The first two baseline boots overlapped another QEMU process. Excluding them,
the largest increase in median drawing time was 4.8% for fills. Treat small
differences as timing variation. No hardware acceleration was measured.
