# Stage 3 checkpoint

Paused at the owner's request to return to another model. Stage 2 is
pushed at 821458992. Stage 3 performance approval is still pending.

The JPEG adaptation uses the kernel's common CPU feature set, cached with
pthread_once. MMX, 3DNow!, SSE and SSE2 remain available when supported.
AVX2 stays unavailable because the kernel does not save YMM state. CMake
patches a private source copy in each build tree. No musl changes were needed.

The MMX RGB32-to-RGB16 converter previously issued an eight-byte
PUNPCKLDQ load at byte offset 12 of a four-pixel row. This read four bytes
past the row. The guard-page test reproduced the fault. Two 32-bit loads
and register unpacks fix it. Short-row loops also avoid forming pointers
before their arrays. RGB565 expansion now uses bit replication in the
scalar tables, matching MMX. Changes are at most one unit per channel.
Blending and glyph helpers perform EMMS before returning.

New tests compare all 65,536 RGB565 inputs and short conversion rows at
guard pages, alpha fills, alpha copies and glyph coverage with varying
widths and pitches. An x87 operation follows each MMX call. The renderer
also checks a clipped alpha fill through the appserver. C++ tests now
exercise random_device, thread rounding inheritance and dynamic linking.

The userspace instruction checker scans the installed ELF files against
matching unstripped code for known exceptions. It checks the .text bytes
match and rejects imports of the specialized libgcc half-precision helpers
from ordinary i686 programs. Exceptions still need runtime review. This
is a scan for selected optional instructions, not a complete instruction
decoder or proof of dispatch correctness.

## Verification at the checkpoint

The selected tests passed on i686 Release (14), SSE2 Release (9) and SSE2
Debug with KASAN (9). They include image boot, JPEG, renderer, static and
dynamic C++, CPU state and instruction checks. The i686 set also includes
the no-FXSR JPEG regression and old-CPU state and dynamic C++ tests.
The JPEG regression previously failed twice with SIGILL while forced MMX
and scalar operation passed. After the patch its normal dispatch passes.
The MMX reference test reproduced the row overread before the load fix.
Hyper-V measurements were captured before the edits. After-change Hyper-V
correctness and performance runs remain pending.

## Resume work

All commands run in Arch WSL under ~/syllable. The Release build trees are
~/build-i686 and ~/build-sse2. Debug with KASAN is ~/build-sse2-debug.
Logs and benchmark preparation are retained in ~/cpu3.

- Review the checker and add negative fixtures, including an unexpected
  SSE2 instruction in i686 code and an imported half-precision helper.
  Extend the selected newer-instruction checks and static archive checks.
- Review libstdc++ random-device selection on heterogeneous processors,
  including RDSEED. The Stage 2 AP admission check covers RDRAND.
- Complete renderer comparisons for every promised alignment and clipping
  case. Current checks exercise short tails, varied pitches, guard pages,
  both alpha-channel modes and a clipped server alpha fill.
- Repeat selected end-to-end workloads on the old CPU models. Stage 4
  still owns the permanent cross-profile CI matrix.
- Complete performance comparisons before accepting the changes under the
  5% policy. No performance approval has been established for Stage 3.

## Benchmark material

The same ~/cpu3/simdbench and drawbench binaries are installed on the two
baseline images, base.img for i686 and fast.img for SSE2. Both are from
821458992. QEMU logs base1, base2, fast1 and fast2 are in ~/cpu3.
Hyper-V logs with the corresponding cpu3 names are under
C:/proj/syllable/wc-graphics. Baseline VHDs are cpu3base.vhd and cpu3fast.vhd.
Each Hyper-V machine shut down and was removed by the test script.

simdbench measures JPEG encode, JPEG decode, RGB565 conversion, alpha fill,
alpha blit and glyphs. drawbench measures existing opaque drawing operations.
Hyper-V used long mode, which scales simdbench batches by 20 and drawbench
by 10. Exclude round zero. Collect after-change runs and additional paired
runs before concluding there is a regression or improvement.

~/cpu3/prep accepts a new image name and profile, for example
sh ~/cpu3/prep after i686. It copies the current image, selects text mode,
installs both saved benchmark binaries and converts a VHD into wc-graphics.
~/cpu3/q.py accepts the image name, boot count and starting number.
Run it from ~/cpu3. It waits for the completion markers after all rows.
Do not overwrite baseline images or logs.

Full Stage 3 before/after benchmarks on QEMU and Hyper-V remain unfinished.
