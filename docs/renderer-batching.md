# Stage 2B. Drawing command batching

The old dispatch loop flushed on every command because at least one of
its inequalities was always true. A single resize could therefore rebuild
the same layer tree once per control. The server now applies commands in
order and finishes each run of compatible changes once, inside the existing
8,180-byte command buffer. No new client API, worker, timer or queue is needed.

- The update starts at the common ancestor of all affected layers. An
  operation of another kind, drawing, scrolling, an invalid view or the
  end of the packet ends a run. A Sync reply follows the update. Top-level
  desktop changes finish while the layer gate is still exclusive.
- Moving siblings can copy from the same bitmap. A different parent or an
  intersection with the bounding box of previous source and destination
  rectangles ends a run before the move. Empty space inside the box can
  cost an extra pass. This keeps bookkeeping constant in size and protects
  source pixels during exchanges.
- Rectangle and whole-view invalidations share the existing damage regions.
  One paint walk preserves transparent child ordering and skips geometry
  and mouse updates. Applications repainting a parent and its transparent
  children together still need recursive invalidation.
- The toolkit mirrors the hide count locally and sends one visibility
  change for a subtree. The server already walks its descendants. On
  attachment, the client sends the child's own hide depth and the server
  supplies inherited visibility, including server-only window state.

## Correctness

Run `ctest --test-dir BUILD -R '^(layout|window|renderer)_test$'`. The new
`layout_test` compares RGB32 snapshots against the same operations separated
by Sync. It exercises two branches, sibling moves and exchanges, drawing
and shape clips, flags, multiple packets, scrolling and drawing after layout.
It also attaches views under a hidden ancestor, checks independent hides,
clicks a moved transparent child and verifies both halves of its repaint
in default and explicitly single-buffered windows. [Stage 2E](renderer-damage.md)
confirmed that both currently draw directly on QEMU and Hyper-V.

QEMU passed the layout and window checks on i686 and SSE2 Release and
SSE2 Debug. Both releases also passed the appserver, renderer, bitmap
access, crowd, desktop, Dock, Folders, AEdit, AView, AClock and terminal
tests. Hyper-V ran `layoutcheck pixels` and `renderer` on both releases.
Screen and mouse assertions use QEMU. Physical hardware remains untested.

For a Debug build only, configure with `-DSYLLABLE_RENDER_STATS=ON` to
log changed packets to appserver stderr. A packet with two disjoint moves
and two invalidations took one region pass, one damage walk and three
exclusive gate closes including presentation. A pair of invalidations
took zero region passes and one damage walk. Repeated overlapping moves
still took 292 passes for 292 commands. Counters default to off.

## Manual measurements

Build the release disks first. From the repository root run

```sh
sh tools/benchmark-layout.sh ~/build-i686
sh tools/benchmark-layout.sh ~/build-sse2 ~/build-i686
```

The optional second directory selects the client binaries. The script runs
QEMU and prints the log directory and raw rounds. Neither timing program is
in the default build or registered with CTest. For Hyper-V use a text-mode
copy of each disk, add the same two clients to its AFS root with afscp,
convert to fixed VHD and use `tools/hyperv-run.ps1` with two CPUs. After
starting the application server, run in the guest

```sh
for n in 10 50 200; do /boot/layoutbench "$n" long || break; done
/boot/drawbench long
```

Both VMs used two CPUs and 512 MiB. QEMU used TCG and qemu32. Hyper-V
used Generation 1. Baseline 99c689a89 and the changed system used identical
i686 clients linked dynamically to each image's toolkit. Each run started
appserver on a fresh text-mode boot and waited four seconds. The manual
QEMU helper waits for input initialization instead. Round zero warms up.
Each cell gives the median milliseconds per batch over rounds 1–7, before
and after, and the change in elapsed time. Lower is better. Compare within
a column because Hyper-V uses longer batches.

The layout client holds the window lock and waits for Sync after each
iteration. This measures processing through the server reply. Asynchronous
painting, interactive frame rate and input latency are outside the timing.
The 10, 50 and 200 control cases use 20, 6 and 2 resizes. The 50 case also
has a 56-view group. Other rows time eight moves of 50 siblings, eight
nested resizes, 16 groups of 100 invalidations, four hide/show cycles and
eight moves with a fill every fifth sibling. Drawing controls use 20,000
fills, 10,000 small copies, 100 large copies and 80 moves with redraw.
Hyper-V multiplies counts by ten except for 200 controls, where it doubles
the count.

| Operation | QEMU i686 | QEMU SSE2 | Hyper-V i686 | Hyper-V SSE2 |
|---|---:|---:|---:|---:|
| Resize 10 | 84.175 → 54.061 (-35.8%) | 78.922 → 50.483 (-36.0%) | 34.998 → 23.010 (-34.3%) | 33.049 → 21.998 (-33.4%) |
| Resize 50 | 323.936 → 87.111 (-73.1%) | 313.995 → 82.143 (-73.8%) | 187.078 → 45.985 (-75.4%) | 170.060 → 42.007 (-75.3%) |
| Resize 200 | 3379.944 → 298.501 (-91.2%) | 3011.551 → 288.637 (-90.4%) | 413.141 → 36.990 (-91.0%) | 394.083 → 35.964 (-90.9%) |
| Sibling moves | 451.800 → 81.397 (-82.0%) | 435.501 → 77.434 (-82.2%) | 277.104 → 43.965 (-84.1%) | 256.073 → 40.992 (-84.0%) |
| Nested layout | 115.456 → 57.567 (-50.1%) | 108.317 → 54.120 (-50.0%) | 45.034 → 24.009 (-46.7%) | 43.015 → 23.006 (-46.5%) |
| Invalidation | 49.128 → 24.004 (-51.1%) | 49.999 → 21.072 (-57.9%) | 25.994 → 10.004 (-61.5%) | 25.009 → 9.985 (-60.1%) |
| Group hide/show | 34.980 → 8.500 (-75.7%) | 33.062 → 8.242 (-75.1%) | 15.021 → 4.002 (-73.4%) | 14.004 → 4.005 (-71.4%) |
| Moves with fills | 460.938 → 134.959 (-70.7%) | 444.899 → 127.048 (-71.4%) | 277.135 → 76.033 (-72.6%) | 258.106 → 70.986 (-72.5%) |
| Fill 4×4 | 78.165 → 77.968 (-0.3%) | 73.973 → 75.141 (+1.6%) | 35.011 → 35.019 (0.0%) | 32.034 → 31.992 (-0.1%) |
| Copy 16×16 | 59.108 → 61.146 (+3.4%) | 59.192 → 60.977 (+3.0%) | 41.015 → 41.016 (0.0%) | 40.014 → 39.996 (0.0%) |
| Copy 512×384 | 55.862 → 56.146 (+0.5%) | 57.150 → 57.129 (0.0%) | 71.948 → 72.031 (+0.1%) | 69.025 → 71.020 (+2.9%) |
| Move and redraw | 212.976 → 211.037 (-0.9%) | 208.982 → 210.009 (+0.5%) | 173.060 → 173.076 (0.0%) | 165.038 → 168.044 (+1.8%) |

Two initial control measurements exceeded the 5% budget. On QEMU SSE2
the small copy went from 59.022 to 62.128 ms (+5.26%). On Hyper-V i686
the large copy went from 68.030 to 72.031 ms (+5.88%). For each of these
two configurations we repeated the entire drawing control set on two more
pairs of fresh boots, changed system first and then baseline first, without
the layout workloads. The four drawing rows for each of those columns use
all 21 timed samples per side. All other cells use the original seven.
The extra pairs measured −3.14% and +7.11% for the small copy and
+0.01% and +1.37% for the large copy. The last QEMU pair also measured
+6.64% for fills. No pooled median exceeded the 5% budget.

The i686 application server grew from 459,416 to 463,512 bytes (+0.89%).
Its ISO also grew by 4,096 bytes. The SSE2 server and ISO sizes and both
toolkit file sizes were unchanged. A separate i686 Hyper-V recheck using
`simdbench long` measured RGB565 expansion at 87.034 → 86.060 ms (−1.12%).
The SSE2 QEMU small-copy check is in the table. These were the two cases
near the budget in [Stage 3](cpu-stage3.md).
