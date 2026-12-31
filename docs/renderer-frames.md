# Stage 3A — Night Courier

Open **Night Courier** from **Media** in the Dock menu or run
`/usr/bin/NightCourier`. Both Release images include the app. Click
inside the window to steer or use W and S. F toggles a borderless window
at desktop size. Space pauses and resumes. Q or Escape exits. The window
can be resized. Its timer stops while paused or on an inactive desktop.

The [installed app](../system/apps/other/nightcourier/main.cpp) shares
its [scene and controls](../system/apps/other/nightcourier/courier.h)
with the manual benchmark. Only the test client records input times,
checks pixels with the host and runs timed workloads. On a prepared test
disk, `/boot/framebench` runs the instrumented demo. The [graphics
follow-ups](graphics-follow-ups.md) track presentation work.

The app adds 31,456 bytes including its embedded icon, plus 109 bytes
for the menu entry on either profile. It uses the existing libraries.
Manual checks launched it from the Dock on QEMU, including a Pentium III
run of the i686 build, and from the shell on Hyper-V.

## Reproduce the checks

Use separate Release builds for i686 and SSE2 with render statistics off.
The benchmark is excluded from the default build and CTest. For QEMU, run
these commands for each configured build directory.

```sh
cmake --build "$build" --target disk_image
sh tools/benchmark-frames.sh "$build"
```

The script builds `disk_program_framebench` explicitly. An optional second
argument selects a different client build for comparing servers. It prints
a fresh results directory. See `run/run/test.out`, `run/run/kernel.log`
and the PPM screenshots inside it. The disk is a disposable copy.

For Hyper-V, prepare a fresh disk in Arch WSL. Set `vhd` to an unused
Windows-accessible path ending in .vhd. Use the same build as above.

```sh
cmake --build "$build" --target disk_program_framebench
disk=$(mktemp -d)/frames.img
cp --sparse=always "$build/image/syllable.img" "$disk"
sh system/sys/kernel/kernel/tests/text_mode.sh "$disk"
"$build/host/afscp" -o 17825792 "$disk" put "$build/disk_programs/framebench" /framebench
qemu-img convert -f raw -O vpc -o subformat=fixed,force_size=on "$disk" "$vhd"
```

Run the timing pass from Windows PowerShell with the Windows path in
`$vhd`. The runner replaces its output directory, so use a fresh name.
Inspect `serial1.txt` for eight timing rows and `framebench passed`, and
check `serial2.txt` for kernel errors.

```powershell
$name = 'syllable-frames-' + [guid]::NewGuid().ToString('N')
.\tools\hyperv-run.ps1 -Disk $vhd -Out $name -Name $name -Cpus 2 -Boot 6 -Wait 120 -PowerOff `
    -Say '/usr/bin/appserver > /boot/appserver.log 2>&1 & sleep 4; /boot/framebench bench'
```

For the separate visual check run `/boot/framebench check` at a guest
shell. At each snapshot message capture the screen, then press Enter.
Compare full with partial at frame 91 and scroll with stream at frame 211.
Each pair must match pixel for pixel and the two scenes must differ.
QEMU automates this and the controls. On Hyper-V these runs used WMI
screen captures and synthetic mouse and keyboard events before timing.
Both guests exercised steering, entering and leaving fullscreen, pause,
resume and quit. The timed client also checks return to its original
window size and a switch to another desktop and back.

An additional i686 compatibility run passed the same QEMU checks with
`-DCPU_MODEL=pentium3` passed to `disk_program_test.cmake`. That CPU has
no SSE2. The tables below exclude this extra run. The ordinary renderer
and installed instruction checks passed on both builds. All six Release
size measures stayed within the project budget for each profile.

## What the numbers mean

Each scene uses nine alpha-blended sprites. The skyline and ships are
generated once. The normal window is 640×360.

| Scene | Work per frame |
|---|---|
| full | Restore the whole background and draw the moving ships. |
| partial | Restore the nine old sprite rectangles, clipped to the window, then draw all ships. |
| scroll | Wrap the skyline with up to two source rectangles. |
| stream | Copy the same scrolling image into a reusable shared RGB32 bitmap and draw it once. |
| overlap | Repeat full with another window covering its right half. |
| scaled | Draw the 640×360 background at 768×432. |
| fullscreen | Scale the same background to the desktop. |
| hd | Rewrite a 1280×720 RGB32 bitmap and scale it to the desktop. This includes the row copies and excludes decoding and colour conversion. |

Each row covers eight warm-ups followed by 120 frames paced at 60 Hz
with a single `Window::Sync()` per frame. Work time in ms starts before
client preparation and ends when Sync returns. Sync is the mean portion
spent in that call. Gap percentiles describe the 119 intervals between
completions. FPS comes from those same intervals. A late frame finishes
after its next scheduled boundary. Expired slots are skipped to avoid
a backlog. These are guest deadlines. The server draws directly and a
host capture during an update can contain an incomplete frame. Sync gives
no physical scanout or tearing guarantee.

The guest monotonic clock advances on timer interrupts. It sets deadlines
but returned zero for many short draws on Hyper-V. For work and gaps the
client uses the CPU timestamp counter when available, converting counts
to milliseconds using elapsed guest time over the full scene. Both guests
used this path. It assumes a stable counter across vCPUs and rejects
backwards samples. The clock-only fallback has coarse resolution.

CPU is active time across the guest divided by elapsed time times the
number of vCPUs. KiB is total guest memory in use at the end of the scene,
including buffers retained from previous scenes. Both VMs had two vCPUs
and 512 MiB. QEMU used TCG and standard VGA. Hyper-V used the synthetic
display. Compare scenes within a guest, since desktop sizes and CPU
execution differ. These single runs establish a baseline for this client.

### QEMU at 1280×800

| Build | Scene | Mean | p50 | p95 | p99 | Sync | Gap p95 | Gap p99 | FPS | Late | Skipped | CPU % | KiB |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| i686 | full | 1.296 | 1.286 | 1.419 | 1.461 | 1.188 | 17.120 | 17.151 | 60.01 | 0 | 0 | 4.6 | 32260 |
| i686 | partial | 0.718 | 0.707 | 0.817 | 0.850 | 0.593 | 17.092 | 17.791 | 60.02 | 0 | 0 | 2.8 | 32284 |
| i686 | scroll | 1.448 | 1.427 | 1.594 | 1.787 | 1.333 | 17.113 | 17.174 | 60.01 | 0 | 0 | 5.0 | 32296 |
| i686 | stream | 2.747 | 2.750 | 2.852 | 2.910 | 1.228 | 17.094 | 17.159 | 60.01 | 0 | 0 | 8.9 | 33208 |
| i686 | overlap | 0.988 | 0.989 | 1.103 | 1.196 | 0.877 | 17.165 | 17.207 | 60.00 | 0 | 0 | 3.7 | 33320 |
| i686 | scaled | 2.085 | 2.074 | 2.208 | 2.344 | 1.975 | 17.122 | 17.152 | 60.01 | 0 | 0 | 6.9 | 33344 |
| i686 | fullscreen | 3.462 | 3.457 | 3.647 | 3.700 | 3.354 | 17.147 | 17.202 | 60.01 | 0 | 0 | 11.1 | 33348 |
| i686 | hd | 8.687 | 8.654 | 8.998 | 9.241 | 3.535 | 17.303 | 17.651 | 59.96 | 0 | 0 | 26.8 | 39672 |
| sse2 | full | 1.328 | 1.313 | 1.495 | 1.625 | 1.214 | 17.123 | 17.162 | 60.00 | 0 | 0 | 4.8 | 32480 |
| sse2 | partial | 0.701 | 0.688 | 0.823 | 0.885 | 0.576 | 17.162 | 17.870 | 60.01 | 0 | 0 | 2.7 | 32508 |
| sse2 | scroll | 1.370 | 1.365 | 1.477 | 1.535 | 1.266 | 17.132 | 17.191 | 60.00 | 0 | 0 | 4.8 | 32520 |
| sse2 | stream | 2.716 | 2.694 | 2.928 | 3.038 | 1.210 | 17.171 | 17.387 | 60.01 | 0 | 0 | 8.9 | 33428 |
| sse2 | overlap | 0.917 | 0.891 | 1.035 | 1.111 | 0.820 | 17.999 | 18.043 | 59.99 | 0 | 0 | 3.4 | 33536 |
| sse2 | scaled | 2.014 | 2.002 | 2.200 | 2.259 | 1.912 | 17.151 | 17.180 | 60.00 | 0 | 0 | 6.8 | 33560 |
| sse2 | fullscreen | 3.411 | 3.392 | 3.597 | 3.611 | 3.309 | 17.127 | 17.190 | 59.99 | 0 | 0 | 10.9 | 33560 |
| sse2 | hd | 8.392 | 8.364 | 8.636 | 8.996 | 3.491 | 17.219 | 17.403 | 60.01 | 0 | 0 | 25.9 | 39888 |

### Hyper-V at 1024×768

| Build | Scene | Mean | p50 | p95 | p99 | Sync | Gap p95 | Gap p99 | FPS | Late | Skipped | CPU % | KiB |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| i686 | full | 0.110 | 0.108 | 0.118 | 0.124 | 0.106 | 17.025 | 17.348 | 60.00 | 0 | 0 | 0.6 | 34344 |
| i686 | partial | 0.044 | 0.043 | 0.049 | 0.089 | 0.040 | 17.018 | 17.030 | 60.00 | 0 | 0 | 0.4 | 34368 |
| i686 | scroll | 0.119 | 0.120 | 0.129 | 0.137 | 0.116 | 17.034 | 17.081 | 60.00 | 0 | 0 | 0.7 | 34380 |
| i686 | stream | 0.200 | 0.186 | 0.246 | 0.284 | 0.105 | 17.069 | 17.076 | 60.01 | 0 | 0 | 0.9 | 35288 |
| i686 | overlap | 0.077 | 0.076 | 0.082 | 0.089 | 0.073 | 17.025 | 17.157 | 59.97 | 0 | 0 | 0.5 | 35396 |
| i686 | scaled | 0.206 | 0.190 | 0.291 | 0.323 | 0.202 | 17.083 | 17.258 | 60.01 | 0 | 0 | 0.9 | 35416 |
| i686 | fullscreen | 0.375 | 0.372 | 0.391 | 0.408 | 0.372 | 17.032 | 17.049 | 60.01 | 0 | 0 | 1.5 | 35420 |
| i686 | hd | 0.758 | 0.737 | 0.858 | 0.866 | 0.402 | 17.158 | 17.329 | 59.99 | 0 | 0 | 2.6 | 41744 |
| sse2 | full | 0.115 | 0.109 | 0.144 | 0.197 | 0.111 | 17.044 | 17.072 | 59.99 | 0 | 0 | 0.6 | 34536 |
| sse2 | partial | 0.047 | 0.044 | 0.066 | 0.070 | 0.043 | 17.021 | 17.030 | 59.99 | 0 | 0 | 0.4 | 34564 |
| sse2 | scroll | 0.174 | 0.166 | 0.249 | 0.272 | 0.169 | 17.051 | 17.078 | 59.99 | 0 | 0 | 0.8 | 34576 |
| sse2 | stream | 0.203 | 0.187 | 0.248 | 0.276 | 0.107 | 17.071 | 17.290 | 59.99 | 0 | 0 | 0.9 | 35484 |
| sse2 | overlap | 0.089 | 0.080 | 0.131 | 0.172 | 0.085 | 17.035 | 17.043 | 59.99 | 0 | 0 | 0.6 | 35588 |
| sse2 | scaled | 0.197 | 0.189 | 0.261 | 0.298 | 0.193 | 17.053 | 17.291 | 59.99 | 0 | 0 | 0.9 | 35608 |
| sse2 | fullscreen | 0.409 | 0.396 | 0.491 | 0.509 | 0.405 | 17.090 | 17.125 | 60.00 | 0 | 0 | 1.5 | 35608 |
| sse2 | hd | 0.909 | 0.882 | 1.184 | 1.354 | 0.436 | 17.295 | 17.586 | 60.01 | 0 | 0 | 3.0 | 41936 |

## Input samples and memory

One sample per action, in ms from the view callback to the next completed
Sync. The animation timer contributes up to a frame of waiting. The
samples use the guest clock and depend on where the input arrived in the
frame. They exclude delivery to the callback, host display work and the
monitor. Base and ready are guest KiB before creating the benchmark
window and after showing it.

| Guest | Click | W | Enter fullscreen | S in fullscreen | Return | Base | Ready |
|---|---:|---:|---:|---:|---:|---:|---:|
| QEMU i686 | 10.024 | 11.221 | 16.988 | 14.009 | 13.054 | 31064 | 32240 |
| QEMU SSE2 | 11.571 | 16.384 | 18.106 | 16.064 | 14.041 | 31288 | 32456 |
| Hyper-V i686 | 6.006 | 10.937 | 17.013 | 2.002 | 9.007 | 33140 | 34324 |
| Hyper-V SSE2 | 15.004 | 3.999 | 8.003 | 15.459 | 16.003 | 33344 | 34512 |

## Decision

All four runs passed both screenshot comparisons and the interaction
checks. There were no missed deadlines or skipped slots in 3,840 timed
frames. Some completion gaps exceeded 16.67 ms even though the work
finished within its assigned slot. Entering fullscreen took up to 18.1 ms
in the separate control samples.

For stationary backgrounds, restoring just the old ship rectangles
reduced average work by 45–47% in QEMU and 59–60% in Hyper-V. For scrolling
the same pixels, reusing two source rectangles was cheaper than rewriting
the shared frame in every run. When pixels really change, even the 720p
producer stayed under 9.3 ms at p99 in QEMU and 1.4 ms in Hyper-V.
The demo window added about 1.15 MiB of guest use. The 720p scene uses
two large bitmaps, one source and one reusable output.

Keep the existing interface for now. Reconsider queued presentation if a
real game or video workload misses deadlines, shows visible tearing or
spends enough time waiting for completion to justify extra buffers.
Measure decoding, audio sync and physical input-to-display latency
separately. Repeat on hardware before choosing a CPU path or treating
the profile differences as repeatable.
