# Stage 4. CPU compatibility in CI

Use [separate build trees](cpu-builds.md). The default CTest run in each
ordinary Release tree includes the extra CPU tests. For a shorter local
run add `-LE cpu-release`. To run just the extra tests use
`ctest --test-dir ~/build-i686 -L cpu-release -j4 --output-on-failure`
and repeat with `~/build-sse2`. Debug and lock-order builds keep their
existing coverage and add no guest boots.

| Guest CPU | i686 Release | SSE2 Release |
| --- | --- | --- |
| Pentium II without MMX or FXSR | Scalar, x87 | Reject |
| Pentium II | MMX, no SSE | Reject |
| Pentium III | MMX and SSE | Reject |
| qemu32 without FXSR | MMX, no usable SSE | Reject |
| Default QEMU | Full normal suite | Full normal suite |
| max | SSE2 | SSE2 |

Each extra supported model uses one installed disk boot for login,
desktop and dock checks, static and dynamic C++ and CPU state, libraries,
libsyllable, JPEG and drawing. The renderer test checks the shared CPU
selector, prints the usable flags and exercises the selected routines
and real server views. It does not instrument the running server.
The unsupported cases must stop before init with the i686 recommendation.
The common kernel also boots two disposable roots with missing and
malformed profiles. Each Release tree checks configuration failures for
wrong musl and GCC markers, the wrong sysroot and incompatible C and C++
compiler defaults. The real toolchains stay untouched.

## Applications

Run `sh tools/test-cpu-profiles.sh ~/build-i686 ~/build-sse2`.
On qemu32, each installation runs the other build's actual test binaries
against its own libraries. Both directions must pass. Check that the
kernel matches and that the dynamic clients really import libc.
An i686 application is the portable choice for either edition. An SSE2
application needs an SSE2-capable host even on the i686 edition. The
installation check applies to the OS. There is no per-program CPU check.

The [workflow](../.github/workflows/kernel.yml) builds i686 Release,
SSE2 Release, SSE2 with the lock checker and SSE2 Debug with KASAN.
A follow-up job unpacks just the two Release disks, host copy tool,
kernel and clients, then runs the two guests concurrently without rebuilding.
The [report](../tools/check-cpu-results.py) checks CTest's JUnit results
for missing or unsuccessful required tests. It reports sizes, CPU paths,
guest uptime and memory in use when the first logged-in desktop has
been checked. Uptime includes the login and screenshot checks. Memory
includes caches. These observations vary with the host and guest load.
Only deterministic Release sizes carry a 5% gate against `1859ace00`.
The driver total covers the 46 release modules. Root file bytes count
regular files by path and exclude symbolic links.

## Local verification

Selected tests passed on i686 Release (28), SSE2 Release (21) and SSE2
Debug with KASAN (16). The lock-order tree was configured to check
registration. The extra groups took 50 seconds on i686 and 26 seconds on
SSE2 with four workers per tree.
Both cross-profile boots together took 30 seconds from the packaged
artifacts. A deliberately omitted test and an oversized ISO fixture
both failed the report. The workflow still needs a hosted run.

## Performance

Against Stage 3 (`1859ace00`), all 1,009 regular files checked per
edition matched byte for byte by SHA-256, including the kernel, built
modules and installed system. All six size measures were unchanged.
The new helpers live on disposable test disks.

Use the [Stage 3 batches](cpu-stage3.md#measurements) with two CPUs and
512 MiB. The initial sequential runs (three boots per version) overlapped
with other tests during the second set. Five QEMU and thirteen Hyper-V
comparisons exceeded 5%, with increases up to 12.42% and 17.15%.
To control for that load, QEMU ran four matched pairs per edition on
separate CPU sets, swapping the sets between runs. Hyper-V ran two
consecutive pairs per edition, reversing the order. The tables report
the paired runs in milliseconds, median of rounds 1 through 7 on each
set of boots, 28 samples per QEMU entry and 14 per Hyper-V entry.
Positive changes mean slower. All 44 paired comparisons were within
5%. The unchanged binaries give no reason to attribute these small
differences to a change in the OS.

### QEMU

| Batch | i686 before | After | Change | SSE2 before | After | Change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| JPEG encode | 115.094 | 117.059 | +1.71% | 119.384 | 123.178 | +3.18% |
| JPEG decode | 78.815 | 79.013 | +0.25% | 83.924 | 86.619 | +3.21% |
| RGB565 → RGB32 | 71.698 | 71.991 | +0.41% | 69.962 | 70.897 | +1.34% |
| Alpha fill | 51.742 | 52.130 | +0.75% | 51.398 | 52.127 | +1.42% |
| Alpha copy | 100.595 | 102.214 | +1.61% | 97.911 | 99.005 | +1.12% |
| Glyph strings | 61.303 | 61.102 | -0.33% | 62.178 | 62.349 | +0.27% |
| RGB32 → RGB565 | 41.995 | 42.676 | +1.62% | 41.004 | 41.432 | +1.05% |
| 4 × 4 fills | 79.556 | 79.093 | -0.58% | 77.327 | 76.576 | -0.97% |
| 16 × 16 copies | 57.993 | 60.099 | +3.63% | 61.431 | 61.123 | -0.50% |
| 512 × 384 copies | 55.962 | 57.112 | +2.05% | 57.029 | 57.459 | +0.75% |
| Move and redraw | 219.803 | 218.442 | -0.62% | 218.105 | 218.654 | +0.25% |

### Hyper-V

| Batch | i686 before | After | Change | SSE2 before | After | Change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| JPEG encode | 158.055 | 158.046 | -0.01% | 178.060 | 177.054 | -0.56% |
| JPEG decode | 125.064 | 125.129 | +0.05% | 144.075 | 144.056 | -0.01% |
| RGB565 → RGB32 | 86.052 | 87.046 | +1.15% | 86.043 | 86.037 | -0.01% |
| Alpha fill | 41.014 | 41.023 | +0.02% | 40.025 | 40.126 | +0.25% |
| Alpha copy | 86.042 | 86.052 | +0.01% | 87.035 | 86.801 | -0.27% |
| Glyph strings | 60.019 | 60.034 | +0.03% | 59.036 | 59.022 | -0.02% |
| RGB32 → RGB565 | 44.023 | 44.025 | +0.01% | 44.020 | 44.020 | +0.00% |
| 4 × 4 fills | 35.008 | 35.030 | +0.06% | 32.035 | 32.965 | +2.90% |
| 16 × 16 copies | 42.013 | 41.998 | -0.03% | 39.998 | 39.980 | -0.05% |
| 512 × 384 copies | 69.531 | 71.031 | +2.16% | 70.808 | 71.031 | +0.32% |
| Move and redraw | 170.082 | 171.120 | +0.61% | 168.063 | 167.991 | -0.04% |
