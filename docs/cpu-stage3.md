# Stage 3. Userspace on i686 and SSE2

Both [profiles](cpu-builds.md) retain MMX for conversion, blending and
antialiased glyphs. The appserver selects its opaque drawing operations
once from the system CPU flags. On i686 the desktop runs without MMX or
SSE. On the SSE2 edition GCC can emit SSE2 throughout userspace.

## Library dispatch

The previous i686 JPEG test died with SIGILL on QEMU with
`-cpu qemu32,fxsr=off`. CPUID reported SSE2 even though the kernel
could not manage XMM state. Forcing MMX or scalar code avoided the crash.
The normal test now passes on that model. A [small port patch](../tools/libjpeg-cpu.patch)
uses the kernel's common CPU features once per process via pthread_once.
The build patches a private copy for each tree. MMX, 3DNow!, SSE and
SSE2 remain available. No AVX2 path is selected because the kernel does
not save YMM state. The unused AVX2 routines are still in libjpeg.

Musl's i386 floating-point environment uses AT_HWCAP from
[Stage 2](cpu-stage2.md). No musl source change was needed.
libstdc++ can choose RDSEED or RDRAND on one CPU and call the selected
function later on another. Secondary CPUs must now match both flags in
both directions. The kernel queries subleaf zero for leaf 7 and checks
the maximum leaf first. These checks occur only when CPUs start.
A CPU with a different set of hardware random instructions stays offline.

## Drawing

RGB565 expansion repeats the high bits in both the scalar tables and MMX.
The old tables disagreed with that rule on 55,710 of 65,536 inputs by at
most one per channel. The tables also serve RGB555. The old RGB32 to
RGB565 loop used an eight-byte memory operand on the last four bytes of
a group. A guard page reproduced the overread. Two eight-byte loads
now cover exactly four pixels. MMX multiply-add combines red and blue,
then the loop adds green and packs the results. At most three tail pixels
use scalar code. The MMX blend loop takes the source pixel directly
from an integer register. The glyph loop replicates coverage across
the three colour bytes, with a zero in the alpha byte, then expands
those bytes into MMX lanes. Both avoid a round trip through the stack.
The SSE2 copy and move loops load a whole 64-byte block before writing
it in ascending order. Rightward moves still process the blocks from
right to left. Tails keep the original direction and bounds.
A solid fill can end with an overlapping four-pixel store because the
colour is constant. Rows shorter than four pixels use the scalar fill.

The renderer test covers all RGB565 inputs, independent source and target
alignments at pixel boundaries, guard pages, the alpha-channel flag,
full glyph coverage values and x87 use after MMX. It checks clipped
conversions in both directions and a clipped alpha copy through real
appserver views with different pitches. The scalar desktop fallback
is exercised on the emulated CPU without MMX.

## Instruction audit

Run `ctest -R 'user_instruction|cpu_state|cxx|jpeg|renderer'` in a built
desktop tree. The [checker](../tools/check-user-instructions.sh) examines
43 installed ELF files per edition, including the loader, applications,
plugins and translators. It checks matching .text bytes before using
unstripped symbols for known exceptions. It also examines libc, libgcc,
libgcc_eh, libstdc++, libsupc++, libstdc++fs, libstdc++exp and libatomic
archives. Test fixtures cover an i686 binary with SSE2 linked from an
archive, SSSE3 in an SSE2 binary and an i686 import of a half-precision
helper. All three must fail with the expected diagnostic.

In i686 libgcc_s, 14 specialized half-precision and bfloat16 helpers use
XMM. The static libgcc archive also has half/decimal conversions and
decimal division helpers that use MXCSR, plus a CPU probe containing
XGETBV. The checker allows these in the runtime and checks what reaches
the image. Ordinary programs cannot import the listed half-precision
helpers on i686. No additional unguarded SIMD was found in the installed
zlib, libpng, FreeType, libsyllable, applications or drivers.
This is a check for selected instructions and symbols. Review dispatch,
new assembly and toolchain changes separately. It cannot prove control
flow, cover future third-party binaries or enforce a per-app CPU level.

## Test results

- QEMU passed 24 selected tests on i686 Release, 20 on SSE2 Release and
  20 on SSE2 Debug with KASAN. The selection covers SMP boot, the kernel
  and userspace instruction checks, CPU state, static and dynamic C++,
  loading libraries, JPEG, the renderer, shared bitmaps, the window
  and desktop. It includes the i686 no-FXSR case and rejection of an
  unsupported CPU on the SSE2 edition. After the last fill adjustment,
  all three builds repeated the renderer, appserver, window, bitmap
  and instruction tests.
- The i686 image ran on three single-CPU models, `pentium2,mmx=off,fxsr=off`,
  `pentium2` and `pentium3`. Each passed desktop, image, renderer, JPEG,
  both C++ tests, dynamic CPU state, libs and libsyllable. The renderer
  ran again on all three after the final fill change.
- On QEMU `max`, dynamic C++ and CPU state passed. The latter reported
  1,568 migrations. On `athlon,sse=off,sse2=off`, the renderer, CPU state
  and JPEG passed with JPEG restricted by `JSIMD_FORCE3DNOW`. This does
  not establish which individual codec routines executed.
- Hyper-V passed six checks per edition on the installed disk. Both
  static and dynamic CPU state and C++ ran, plus JPEG and the renderer.
  Every program reported exit status zero in the serial log.

The guests cover emulated older CPUs and modern virtual CPUs. Testing on
physical pre-SSE2 hardware and CPUs with different random-instruction
features is outstanding. See [open items 101, 104 and 150](open-items.md).
The permanent cross-profile CI matrix belongs to Stage 4.

## Measurements

Compare Release (`0a2b7dd62`) against Stage 2 (`821458992`) **within each edition**.
The same i686 clients ran on all four disks. They were read back from
AFS and compared byte for byte. The RGB32 source includes one extra row
so the old converter can finish the benchmark. The guard-page test uses
no such padding.

Each guest had two CPUs and 512 MiB. Start in text mode, launch the
application server, wait four seconds, run `simdbench` then `drawbench`.
QEMU used TCG and standard VGA. Hyper-V used Generation 1 guests,
synthetic video and fixed VHDs converted from the same raw disks.
Use `sh tools/benchmark-simd.sh ~/build-i686 3` for the first workload
on QEMU. The optional third argument supplies an existing client for
a different image. See [opaque drawing](renderer.md) for the other client.

A normal batch uses 256 by 192 images, 12 encodes, 12 decodes, 64
expansions, 32 alpha fills, 32 alpha copies, 800 strings and 64 packs.
The drawing client times 20,000 fills of 4 by 4, 10,000 copies of
16 by 16, 100 copies of 512 by 384 and 80 moves with redraw and sync.
Hyper-V used `long` for both clients, multiplying those counts by 20 for
the first seven rows and by 10 for the last four. Times across hypervisors
therefore represent different amounts of work.

Each table entry is a median in milliseconds. Discard round zero on
each boot and pool rounds 1 through 7. A positive change is slower.
For QEMU the first three boots per build used alternating baseline
and candidate runs. Host load affected the results, particularly JPEG
decode and small fills. Three more boots per build ran the two versions
alongside each other on separate CPU sets, swapping the sets for the
middle pair. All six boots count, giving 42 samples per entry.

Hyper-V used separate sets of three boots per build. The initial i686
RGB565 expansion median increased 5.92%. Two additional i686 pairs ran
back to back in opposite orders. All five boots count for i686 (35
samples), and all three for SSE2 (21 samples). Some tests ran concurrently
with these measurements. Per-boot results vary on this host. For example,
the first i686 Hyper-V expansion batch took 93.763 ms at the median,
while the third took about 87 ms.

### QEMU

| Batch | i686 before | After | Change | SSE2 before | After | Change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| JPEG encode | 117.715 | 115.804 | -1.62% | 125.478 | 118.116 | -5.87% |
| JPEG decode | 79.061 | 81.647 | +3.27% | 87.364 | 84.155 | -3.67% |
| RGB565 → RGB32 | 70.588 | 71.079 | +0.70% | 70.029 | 69.918 | -0.16% |
| Alpha fill | 52.005 | 52.488 | +0.93% | 52.092 | 52.373 | +0.54% |
| Alpha copy | 99.421 | 102.109 | +2.70% | 97.561 | 98.329 | +0.79% |
| Glyph strings | 95.891 | 61.978 | -35.37% | 65.064 | 62.132 | -4.51% |
| RGB32 → RGB565 | 48.330 | 42.056 | -12.98% | 48.056 | 41.078 | -14.52% |
| 4 × 4 fills | 77.056 | 80.177 | +4.05% | 76.923 | 78.401 | +1.92% |
| 16 × 16 copies | 61.487 | 60.078 | -2.29% | 59.135 | 62.014 | +4.87% |
| 512 × 384 copies | 65.102 | 57.638 | -11.47% | 65.043 | 56.984 | -12.39% |
| Move and redraw | 228.278 | 217.955 | -4.52% | 228.441 | 215.589 | -5.63% |

### Hyper-V

| Batch | i686 before | After | Change | SSE2 before | After | Change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| JPEG encode | 158.103 | 160.059 | +1.24% | 179.093 | 178.051 | -0.58% |
| JPEG decode | 126.079 | 126.681 | +0.48% | 145.356 | 144.072 | -0.88% |
| RGB565 → RGB32 | 84.054 | 88.145 | +4.87% | 84.043 | 85.050 | +1.20% |
| Alpha fill | 41.020 | 41.026 | +0.01% | 41.018 | 40.021 | -2.43% |
| Alpha copy | 88.060 | 87.044 | -1.15% | 88.612 | 86.045 | -2.90% |
| Glyph strings | 64.044 | 60.028 | -6.27% | 64.031 | 59.030 | -7.81% |
| RGB32 → RGB565 | 49.034 | 44.038 | -10.19% | 49.029 | 44.020 | -10.22% |
| 4 × 4 fills | 36.021 | 35.009 | -2.81% | 33.424 | 32.020 | -4.20% |
| 16 × 16 copies | 41.324 | 42.022 | +1.69% | 39.024 | 39.582 | +1.43% |
| 512 × 384 copies | 69.029 | 70.041 | +1.47% | 70.842 | 70.030 | -1.15% |
| Move and redraw | 166.111 | 171.057 | +2.98% | 164.080 | 166.190 | +1.29% |

### Interpretation and size

RGB565 packing improved on both platforms and both editions. The largest
gain was i686 glyph drawing on QEMU. The original safe packing loop was
slower on Hyper-V, and a separate fast path for narrow fills showed a
move-and-redraw regression during tuning. The final implementation uses
one SIMD fill loop for all widths of four pixels or more. It needs no
new CPU feature or library.

All 44 time comparisons stayed within the 5% regression limit on the
pooled medians. Two came close at +4.87%, the SSE2 16 by 16 copy on
QEMU and i686 RGB565 expansion on Hyper-V. Keep both in the next
comparison. Frame rates on physical hardware remain unmeasured.

| Size in bytes | i686 before | After | SSE2 before | After |
| --- | ---: | ---: | ---: | ---: |
| Kernel | 688,292 | 688,500 | 688,292 | 688,500 |
| Appserver | 459,416 | 459,416 | 471,704 | 475,800 |
| libjpeg | 735,012 | 735,024 | 923,428 | 923,440 |
| libsyllable | 1,615,428 | 1,615,428 | 1,611,332 | 1,611,332 |
| ISO | 26,294,272 | 26,294,272 | 26,695,680 | 26,699,776 |

Both profiles had identical kernel binaries. Rebuilt Release appservers
matched the versions on the benchmark disks byte for byte. The largest
relative size change was +0.87% for the SSE2 appserver. Median guest
memory in use before starting the server changed from 21,026 to 21,016
KiB on QEMU i686 and 21,066 to 21,084 KiB on QEMU SSE2. On Hyper-V
it went from 23,012 to 23,004 KiB and 23,180 to 23,148 KiB respectively.
This includes caches. Desktop idle memory and time to the desktop were
outside these text-mode benchmark runs.
