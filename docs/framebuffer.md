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

## Stage 1. Framebuffer caching

The kernel selects one type for each physical display page. On i386 it
sets PAT entry 1 to write combining (WC) at CPU startup and verifies the
register on each CPU before use. The console, server and read-only aliases
select that entry with PWT. QEMU's display driver can extend the boot range
into unused pages of the video aperture. No cache register changes on
open, remap, fork or close. A mapping owns its page table entries only.

Without PAT, the boot CPU can reserve WC MTRRs for the page-aligned boot
range. Each block must fit exactly, with no overlap with a firmware entry.
Failure leaves the table intact and the display uses uncached pages (UC).
Hyper-V keeps its platform default after the read-heavy test below.
`get_area_info()` reports `AREA_WRCOMB` for a fully WC-configured mapping.
This describes kernel configuration. Hardware and the hypervisor can
further constrain the effective memory type.

Run `ctest -R framebuffer` for PAT, a firmware UC overlap and a CPU without
either feature. The tests check aliases, a locked mapping inherited on
fork, remapping, the highest advertised mode's last page, screen contents,
console restoration and four immediate reopens. SeaBIOS covers the PCI
window with UC. A separate table fixture exercises successful allocation,
mask width, alignment, exhaustion and overlap without altering firmware.

### Stage 1 measurements

Release against `0b47546c1`, two CPUs and 512 MiB. Lower times are better.
The same workloads ran on each build with round zero discarded. The direct
test times map, fill, copy and teardown separately. It drains writes after
each pass and excludes display notifications.

On QEMU i386 with standard VGA at 1280 by 800, run
`sh tools/benchmark-framebuffer.sh ~/build-kernel 3` and
`sh tools/benchmark-drawing.sh ~/build-kernel 6`. The table gives medians
over 21 direct and 42 server batches per build. QEMU software emulation
checks the code paths and cannot predict physical video memory bandwidth.

| QEMU batch | Before | Stage 1 | Change |
| --- | ---: | ---: | ---: |
| Create and map | 0.379 ms | 0.311 ms | −17.94% |
| 16 screen fills | 45.055 ms | 45.988 ms | +2.07% |
| 16 screen copies | 71.638 ms | 70.999 ms | −0.89% |
| 20,000 small fills | 82.072 ms | 83.067 ms | +1.21% |
| 10,000 small bitmaps | 66.397 ms | 65.988 ms | −0.62% |
| 100 large bitmaps | 84.157 ms | 83.884 ms | −0.32% |
| 80 moves with redraw | 263.932 ms | 262.918 ms | −0.38% |

Median unmap time was below timer resolution in both builds. Median guest
memory growth during server startup stayed at 8,788 KiB and successful
programs in the crowd test went from 32 to 33 per boot. Kernel text grew
by 320 bytes and console text by 544. The appserver and libsyllable file
sizes were unchanged.

On Hyper-V Generation 1, use `tools/hyperv-run.ps1` with a text-mode
disk containing `fbbench` and `drawbench`. Run the former three times
on the serial shell, start the application server, then run the latter
three times. Both used the synthetic display at 1024 by 768. Three boots
per build, in before/after, after/before, before/after order, gave 63
timed batches each. The 256 passes per direct batch keep the measurements
above the guest clock tick. Map and unmap were timed individually.

| Hyper-V batch | Before | Stage 1 | Change |
| --- | ---: | ---: | ---: |
| Create and map | 5.968 ms | below resolution | |
| Unmap | 5.849 ms | below resolution | |
| 256 screen fills | 33.253 ms | 34.043 ms | +2.38% |
| 256 screen copies | 56.035 ms | 57.040 ms | +1.79% |
| 20,000 small fills | 3.974 ms | 3.955 ms | −0.48% |
| 10,000 small bitmaps | 4.003 ms | 4.003 ms | 0.00% |
| 100 large bitmaps | 7.091 ms | 7.013 ms | −1.10% |
| 80 moves with redraw | 18.992 ms | 19.024 ms | +0.17% |

The first pair alone gave +7.50% for fills, +6.46% for copies and +5.67%
for moves. The medians above include it. Direct writes have no demonstrated
speedup. The repeatable saving is at mapping boundaries.

An earlier trial with PAT WC on Hyper-V took 1,858 ms for 80 moves with
redraw, against 21 ms on the original image. The server reads pixels during
moves. Keep the platform type here and include this workload when testing
physical display drivers.

## Earlier private screen measurements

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
