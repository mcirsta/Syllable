# Stage 5 performance budgets

The [machine-readable baseline](budgets.csv) covers the i686 and SSE2
Release systems at `95d5630f7` with Stage 5 test helpers on disposable
disks. The measurements were taken on 2026-12-30 on a Xeon E5-2697A v4
host with GCC 16.2.0 user builds. The kernel, drivers, libraries and
applications are unchanged. Stage 5C is closed.

## Review a change

Compare the same OS, client, hypervisor and workload against its own
baseline. Cross-profile differences help choose what to investigate.
They do not measure a change to an existing build. Give Hyper-V more
weight when choosing optimizations for hardware. TCG translates the
instruction stream and can give a different ranking.

The [lightweight policy](lightweight-policy.md) blocks a repeatable
increase above 5% unless a maintainer explicitly accepts the reason.
The manual report returns a failure for an increase above 5% in a size
or in a median when both corresponding boots also exceed 5%. An increase
in the median without both confirmations prints `RECHECK`. Repeat it on
an idle host and resolve it before accepting the change. Review the
per-boot values and dispersion even when the median passes. Record an
accepted increase and its reason here before updating the CSV. Existing
[Stage 4](cpu-stage4.md) CI size checks stay in place.

## Stage 3G local formats exception

The owner accepted the additional [shared codecs](playback-formats.md).
Only the Release root and ISO measurements below replace the four Stage
3F baselines in the CSV and the CI size check. The 5% limit remains in
force for subsequent changes. No playback timing runs in normal CI.

| Profile | Root bytes after 3F | Root bytes after 3G | ISO bytes after 3F | ISO bytes after 3G |
| --- | ---: | ---: | ---: | ---: |
| i686 | 28,392,855 | 31,187,589 | 29,626,368 | 32,419,840 |
| SSE2 | 29,072,227 | 32,915,409 | 30,306,304 | 34,148,352 |

## Stage 3F desktop image exception

The owner accepted the one-time cost of installing [MediaPlayer](mediaplayer.md),
the two shared libraries, the launcher and FFmpeg notices. The four root
and ISO rows in the CSV and the corresponding limits in the CI size check
used the measured Stage 3F Release sizes. The 5% rule and every other
baseline are unchanged. The earlier Stage 5 measurements below are historical.

| Profile | Root bytes before 3F | Root bytes after 3F | ISO bytes before 3F | ISO bytes after 3F |
| --- | ---: | ---: | ---: | ---: |
| i686 | 25,170,894 | 28,392,855 | 26,394,624 | 29,626,368 |
| SSE2 | 25,563,546 | 29,072,227 | 26,787,840 | 30,306,304 |

## Stage 5C decision

Keep both CPU profiles, the existing compiler flags and the libraries as
built. Leave SIMD selection to libjpeg-turbo using the CPU features
reported by Syllable. The owner accepted this approach without changing
the budgets. The observations below remain useful for future comparisons.

- **JPEG.** On Hyper-V the native SSE2 pairing took
  11.9% longer to encode and 13.1% longer to decode. Keeping the same
  i686 client on both systems gives 156.10 versus 176.06 ms to encode
  and 126.06 versus 143.06 ms to decode. Both boot orders show the gap.
  It follows the installed system much more closely than the client.
  The SSE2 libjpeg is 188,416 bytes larger. The measurements do not
  establish why the time or size differs.
- **Preserve the wins.** On Hyper-V, the native SSE2 pairing took 24.9%
  less time to decompress with zlib and 8.7% less to read PNG. Small
  fills and copies took 8.6% and 7.1% less time. Scaling was within 3%.
  The short decompression batch is particularly sensitive to timer
  resolution. Recheck with a longer batch before tuning it.
- **Check the host before tuning.** The SSE2 double loop took 23.9%
  longer under TCG and about the same time on Hyper-V. Small copies
  reversed rank between hosts. Both systems selected SSE2 for opaque
  drawing on these CPUs and retained the MMX paths.
- **Treat launch results cautiously.** The SSE2 system used 238 KiB more
  idle RAM on Hyper-V and 296 KiB more on QEMU. The editor RAM delta was
  122 KiB higher on Hyper-V and 128 KiB lower on QEMU. Repeat first
  launches before drawing conclusions about individual programs.

## Release size budgets in bytes

Sizes come from the original Release trees. The driver total covers the
46 installed modules. Root counts regular files by path and excludes
symbolic links. The fixed-capacity raw disk includes unused space, so
root file bytes track installed content. ISO bytes track distribution size.

| Component | i686 | SSE2 | Difference |
| --- | ---: | ---: | ---: |
| Kernel | 688,500 | 688,500 | 0.0% |
| Drivers | 2,010,028 | 2,010,028 | 0.0% |
| Root files | 25,074,601 | 25,479,541 | +1.6% |
| ISO | 26,294,272 | 26,699,776 | +1.5% |
| Appserver | 459,416 | 475,800 | +3.6% |
| Desktop | 40,884 | 40,752 | -0.3% |
| Terminal | 126,928 | 126,928 | 0.0% |
| File browser | 73,744 | 69,648 | -5.6% |
| Editor | 201,456 | 201,456 | 0.0% |
| libsyllable | 1,615,428 | 1,611,332 | -0.3% |
| libjpeg | 735,024 | 923,440 | +25.6% |

## Login and first launch

Each cell is the median of two fresh boots. The desktop and application
RAM measurements are changes in guest memory use. Idle RAM is the total.

| Measurement | Hyper-V i686 | Hyper-V SSE2 | QEMU i686 | QEMU SSE2 |
| --- | ---: | ---: | ---: | ---: |
| boot (ms) | 6,200.53 | 6,142.70 | 8,413.74 | 8,491.70 |
| idle (KiB) | 41,132 | 41,370 | 39,966 | 40,262 |
| desktop (ms) | 254.16 | 258.65 | 2,830.13 | 2,811.54 |
| desktop (KiB) | 6,328 | 6,596 | 7,066 | 7,346 |
| aterm (ms) | 41.04 | 42.53 | 229.70 | 221.34 |
| aterm (KiB) | 1,408 | 1,412 | 1,276 | 1,278 |
| FileBrowser (ms) | 44.58 | 44.36 | 313.29 | 292.16 |
| FileBrowser (KiB) | 1,346 | 1,346 | 1,216 | 1,340 |
| aedit (ms) | 72.58 | 76.04 | 615.32 | 628.27 |
| aedit (KiB) | 2,292 | 2,414 | 2,396 | 2,268 |

## Workload budgets in milliseconds per batch

Columns give the installed OS first and the benchmark client second.
Read across the first or last two columns of times to isolate the client
profile. Hold the client fixed to compare systems. The last column compares
the two native pairings. Positive means slower. Batch sizes differ between
hypervisors.

### Hyper-V

| Batch | i686 / i686 | i686 / SSE2 | SSE2 / i686 | SSE2 / SSE2 | Native Δ |
| --- | ---: | ---: | ---: | ---: | ---: |
| Pipe round trip | 100.06 | 101.54 | 100.06 | 102.01 | +2.0% |
| Pipe with x87 | 115.06 | 115.08 | 114.12 | 115.07 | 0.0% |
| Pipe with SSE2 | 114.08 | 115.08 | 114.07 | 115.07 | +0.9% |
| Semaphore | 123.04 | 123.06 | 123.06 | 123.07 | 0.0% |
| Mutex | 85.06 | 85.06 | 85.06 | 85.06 | 0.0% |
| Fork and wait | 126.08 | 128.07 | 127.97 | 127.59 | +1.2% |
| Integer | 26.00 | 26.38 | 26.02 | 26.01 | 0.0% |
| Double | 20.01 | 20.01 | 20.01 | 20.00 | -0.1% |
| Copy aligned | 20.98 | 20.91 | 20.99 | 20.47 | -2.4% |
| Fill aligned | 16.01 | 16.78 | 16.01 | 16.01 | 0.0% |
| Copy offset | 22.96 | 22.97 | 23.01 | 22.97 | 0.0% |
| Fill offset | 16.98 | 17.01 | 16.49 | 17.01 | +0.2% |
| Allocate and free | 422.66 | 423.74 | 422.00 | 423.71 | +0.2% |
| zlib compress | 286.63 | 287.62 | 287.57 | 288.15 | +0.5% |
| zlib decompress | 7.99 | 8.00 | 6.00 | 6.00 | -24.9% |
| PNG write | 178.61 | 180.25 | 179.09 | 178.62 | 0.0% |
| PNG read | 35.04 | 35.96 | 31.99 | 32.01 | -8.7% |
| FreeType raster | 62.03 | 61.53 | 61.05 | 61.04 | -1.6% |
| JPEG encode | 156.10 | 157.07 | 176.06 | 174.65 | +11.9% |
| JPEG decode | 126.06 | 126.06 | 143.06 | 142.62 | +13.1% |
| RGB565 to RGB32 | 87.05 | 87.04 | 85.06 | 85.04 | -2.3% |
| Alpha fill | 41.02 | 41.02 | 40.52 | 40.03 | -2.4% |
| Alpha copy | 86.06 | 86.55 | 86.05 | 86.05 | 0.0% |
| Draw text | 61.03 | 60.03 | 58.02 | 58.03 | -4.9% |
| RGB32 to RGB565 | 44.03 | 44.03 | 44.02 | 44.03 | 0.0% |
| Fill 4 × 4 | 35.02 | 35.00 | 32.02 | 32.00 | -8.6% |
| Copy 16 × 16 | 42.02 | 41.03 | 39.04 | 39.02 | -7.1% |
| Copy 512 × 384 | 68.05 | 69.03 | 68.04 | 68.04 | 0.0% |
| Move and redraw | 205.10 | 203.62 | 200.62 | 199.30 | -2.8% |
| Lanczos scaling | 155.08 | 154.08 | 152.58 | 151.07 | -2.6% |
| Window creation | 110.06 | 109.06 | 109.05 | 107.45 | -2.4% |

### QEMU TCG

| Batch | i686 / i686 | i686 / SSE2 | SSE2 / i686 | SSE2 / SSE2 | Native Δ |
| --- | ---: | ---: | ---: | ---: | ---: |
| Pipe round trip | 252.15 | 253.43 | 256.13 | 253.00 | +0.3% |
| Pipe with x87 | 309.84 | 314.47 | 316.28 | 308.29 | -0.5% |
| Pipe with SSE2 | 310.82 | 311.36 | 313.29 | 306.95 | -1.2% |
| Semaphore | 133.26 | 137.65 | 127.23 | 135.90 | +2.0% |
| Mutex | 57.48 | 57.09 | 56.05 | 56.47 | -1.8% |
| Fork and wait | 52.59 | 53.24 | 53.15 | 55.00 | +4.6% |
| Integer | 3.01 | 3.42 | 3.26 | 3.04 | +0.7% |
| Double | 90.21 | 110.99 | 95.25 | 111.78 | +23.9% |
| Copy aligned | 23.36 | 22.99 | 23.00 | 23.07 | -1.2% |
| Fill aligned | 15.97 | 16.00 | 16.03 | 15.99 | +0.1% |
| Copy offset | 23.02 | 23.02 | 23.02 | 23.36 | +1.5% |
| Fill offset | 15.99 | 16.03 | 15.98 | 16.00 | +0.1% |
| Allocate and free | 102.39 | 97.14 | 103.82 | 102.28 | -0.1% |
| zlib compress | 70.04 | 70.20 | 75.61 | 75.74 | +8.1% |
| zlib decompress | 4.50 | 4.44 | 3.99 | 3.60 | -20.1% |
| PNG write | 52.12 | 52.86 | 54.07 | 55.14 | +5.8% |
| PNG read | 10.56 | 10.12 | 10.61 | 10.50 | -0.5% |
| FreeType raster | 41.61 | 42.06 | 43.99 | 44.19 | +6.2% |
| JPEG encode | 114.17 | 114.20 | 115.51 | 114.27 | +0.1% |
| JPEG decode | 77.13 | 76.75 | 85.41 | 84.60 | +9.7% |
| RGB565 to RGB32 | 71.04 | 71.15 | 69.59 | 68.58 | -3.5% |
| Alpha fill | 52.04 | 52.11 | 52.06 | 49.31 | -5.2% |
| Alpha copy | 98.36 | 99.14 | 100.05 | 98.55 | +0.2% |
| Draw text | 59.34 | 60.98 | 59.31 | 56.56 | -4.7% |
| RGB32 to RGB565 | 40.75 | 41.03 | 40.08 | 39.53 | -3.0% |
| Fill 4 × 4 | 84.96 | 84.44 | 86.86 | 84.63 | -0.4% |
| Copy 16 × 16 | 59.68 | 60.61 | 67.61 | 67.46 | +13.0% |
| Copy 512 × 384 | 66.72 | 66.79 | 69.51 | 69.70 | +4.5% |
| Move and redraw | 275.81 | 275.38 | 270.30 | 271.81 | -1.5% |
| Lanczos scaling | 158.69 | 157.76 | 158.56 | 153.90 | -3.0% |
| Window creation | 153.17 | 151.84 | 155.75 | 156.16 | +2.0% |

## Run the comparison manually

Start with two complete, tested [Release builds](cpu-builds.md) of the
same revision, including the disks, ISO files and JPEG tests. Use an idle
host. Keep the hardware, VM configuration, compiler versions and background
load fixed. Run the two hypervisors in sequence. Use a fresh directory
for each campaign. No benchmark is a CTest or a workflow step.

In Arch WSL, from the repository root, prepare both disks and run QEMU.

```sh
out=$HOME/bench-01
python3 tools/benchmark-profiles.py "$out" --prepare ~/build-i686 ~/build-sse2 --vhd --qemu
win=/mnt/c/proj/syllable/wc-graphics/bench-01
mkdir "$win"
cp tools/hyperv-run.ps1 tools/benchmark-profiles.ps1 "$out"/*.vhd "$win/"
```

The VHDs are fixed-size conversions of the same raw disks. The guest
helpers go onto copies only. Never run the guest setup on an installed
system. Use Windows PowerShell with Hyper-V access for the second half.

```powershell
Set-Location C:\proj\syllable\wc-graphics\bench-01
.\benchmark-profiles.ps1 -Directory .
```

Back in the same WSL shell, validate both sets and compare them.

```sh
python3 tools/profile-results.py "$out" --hyperv "$win" \
    --compare docs/budgets.csv > "$out/results.csv"
```

Keep the serial logs with the results. Omit `--compare` to report without
a reference. The report checks both runs of each pairing, the installed
profile, client order, SIMD features, renderer checks, JPEG fixture output
and every batch including the warm-up. It rejects missing, duplicate,
nonpositive and nonfinite timing samples. A failed guest invalidates
the comparison. Review the guest logs before accepting a new baseline.

## Measurement details

Both VMs have two vCPUs and 512 MiB. QEMU 11.1.4 uses TCG, qemu32,
standard VGA and temporary writes. Hyper-V uses Generation 1 with the
existing Hyper-V runner, IDE boot and fixed RAM. Each boots i686, SSE2,
SSE2, i686 in order. The first two boots run the i686 client first,
the last two run the SSE2 client first. Each guest uses its installed
libraries. The static pipe and synchronization benchmark includes its
client's musl. The same i686 probe measures the installed desktop and
applications once per boot, independently of client order.

- **Boot** is guest monotonic uptime at the first user startup hook.
  It includes the scripted login wait and keyboard input. QEMU waits
  three seconds after the serial prompt. Hyper-V waits six seconds after
  VM start before serial setup. Compare boot times only within a host.
- **Desktop** runs from the pre-exec stamp in a temporary launcher to
  the startup hook after registrar notification. Its memory delta includes
  concurrent session startup. Idle RAM is sampled three seconds after
  observing that hook. RAM is whole-guest used pages, including caches.
- **Cold applications** run once per fresh guest, in order, as the
  logged-in user. Start is fork to first visible window event for that
  application's signature. Measure the guest RAM change after one second,
  terminate the app, reap it and allow one second before the next launch.
  The terminal includes its shell. Shared services and caches can be warm.
  Window visibility can precede paint. The RAM result includes shared pages.
- **Workloads** use guest elapsed milliseconds per batch. Pipe round trips
  include scheduling and I/O, so they cannot isolate a single context switch.
  Round zero
  warms up each client. The median covers seven retained rounds per boot,
  fourteen per pairing. The CSV gives the median absolute deviation
  (MAD) in the same unit and both per-boot medians. Startup and memory
  have just two observations each. The two individual values matter
  more than small differences in their medians.

| Batch | QEMU work per round | Hyper-V multiplier |
| --- | --- | ---: |
| Pipe, x87, SSE2 | 2,000 request/reply pairs per mode including thread setup | 10 |
| Semaphore, mutex | 500,000 uncontended pairs each | 10 |
| Fork | 32 fork, exit and wait cycles | 10 |
| Integer, double | 1 million unsigned recurrence steps or weighted additions | 20 |
| Copy, fill | 512 × 48 KiB, 64-byte aligned or both pointers offset by one | 20 |
| Allocation | 32 groups of 64 allocations, touch and reverse free, 16–1,024 bytes | 20 |
| zlib, PNG | 8 zlib or 4 PNG operations per direction, 128 × 96 RGBA | 20 |
| FreeType | 4 passes over ASCII 33–126, Nimbus Sans at 16 pixels | 20 |
| JPEG | 12 operations per direction, 256 × 192 RGB | 20 |
| RGB565, blending | 64 conversions or 32 blends per direction or operation, 256 × 192 | 20 |
| Glyphs | 800 draws of a fixed string | 20 |
| Screen drawing | 20,000 fills at 4 × 4, 10,000 copies at 16 × 16, 100 copies at 512 × 384 | 10 |
| Move | 80 synchronized moves and redraws of the same window | 10 |
| Scale | 2 Lanczos resizes from 512 × 384 to 128 × 96 | 10 |
| Window | 16 create, sync and close cycles without showing | 10 |

Arithmetic has fixed reference values. Copies, fills and lossless codecs
check data, FreeType checks raster output and scaling checks dimensions.
Separate JPEG and renderer fixtures check decoding and drawing on each
pairing. The timed drawing loops do not read back the screen.
