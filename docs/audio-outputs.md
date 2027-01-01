# Stage 3I — analogue HD Audio and playback recovery

## What changed

1. **Controller discovery.** Probe known controllers and conventional PCI
   class 04:03:00. Check BAR, IRQ, PCI bus mastering, stream capabilities
   and command rings. Derive the first output descriptor and interrupt
   from GCAP. Try the reported codec addresses until one works. No device
   node is published without a usable stereo path.
2. **Routes.** Bound short and long connection lists, range expansion and
   traversal. Configure connected analogue speaker, line and headphone
   outputs, including selector, amp gain and EAPD where supported. Share
   a compatible format. Free the discovery graph after programming.
   The read-only query gives IDs, routes and rates without raw codec access.
3. **DMA.** Acknowledge stream errors, account for actual progress, wake
   blocked writers on interruption and stop DMA before freeing buffers.
   Suspend invalidates the writer. Resume resets the rings and codec.
4. **[Shared playback](audio-mixer.md).** One active controller serves up to
   16 streams. Automatic selection follows the mixer. An explicit conflict
   returns EBUSY. The player can reopen and resample once after losing a
   connection. There is no new PCM copy, poll loop or resident service.
5. **[MediaPlayer](mediaplayer.md).** Tracks offers output selection. File
   information shows the current format, device, buffering and sync.
6. **Validation.** Both Release profiles ran on two-vCPU guests. QEMU TCG
   used HDA at 48 kHz. VirtualBox used HDA at 44.1 kHz with the null
   backend and output enabled. Hyper-V exposed no supported PCM device.
   Its private mixer runs a timed sink 2% fast. It measures software only.

## Manual comparison

The reference is `5bea756e9`. VirtualBox used the same rate-aware test
client on both versions. The old 48 kHz assertion rejected a correct
1,323,000-frame playback. Each comparison below uses one hypervisor at
a time. A concurrent stress pass saw QEMU's displayed counts to
271 and 326. It is excluded from the comparison. Final failure-path
checks for physical address lookup, spurious interrupts and paused seek
were added after the initial performance disks. The final two-controller and
recovery runs exercised the resulting builds. Physical DMA faults and
interrupt storms remain untested.

### 720p30 H.264 with audio, 30 seconds

Each entry gives before → after. CPU is guest-wide active time divided
by all CPU time. Peak is the largest drop in free pages, including cache.
First measures the delay until the first picture. Age is the mean audio
clock minus picture timestamp in the last sampling window. The decoder
can skip frames before the view counts drops.

| Guest | Frames shown / 900 | CPU % | First ms | Peak KiB | Age ms | Underruns |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| QEMU i686 | 487 → 538 | 97.3 → 97.4 | 976 → 755 | 32144 → 32160 | 72.0 → 62.8 | 0 → 0 |
| QEMU SSE2 | 600 → 616 | 97.3 → 97.7 | 893 → 726 | 32460 → 32352 | 48.4 → 42.5 | 0 → 0 |
| Hyper-V i686 | 900 → 900 | 7.3 → 7.9 | 101 → 94 | 34436 → 34460 | 17.5 → 17.5 | 0 → 0 |
| Hyper-V SSE2 | 900 → 900 | 6.1 → 6.2 | 93 → 88 | 33224 → 33236 | 17.3 → 17.9 | 0 → 0 |
| VirtualBox i686 | 896 → 899 | 18.7 → 17.0 | 1683 → 1621 | 34804 → 34828 | 17.9 → 18.9 | 1 → 0 |
| VirtualBox SSE2 | 889 → 898 | 17.8 → 16.3 | 1430 → 1281 | 33620 → 35028 | 19.4 → 18.9 | 0 → 1 |

All runs drained the expected frame count. QEMU remains CPU-bound.
Single runs cannot establish a frame-rate improvement. The virtual
devices do not measure display-to-speaker latency.

### Mixer CPU %

Medians of three one-second trials. Direct and the 1–16 stream columns
use 512-frame periods. The final two use a single shared stream.

| Guest | Direct | 1 | 2 | 4 | 8 | 16 | 256 | 128 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| QEMU i686 | .86 → .84 | 3.16 → 3.21 | 5.26 → 5.32 | 8.14 → 7.77 | 12.80 → 12.93 | 21.45 → 21.40 | 5.60 → 5.43 | 10.65 → 10.94 |
| QEMU SSE2 | .85 → .87 | 3.65 → 3.57 | 5.75 → 5.72 | 8.87 → 8.55 | 14.63 → 14.17 | 24.25 → 24.54 | 6.60 → 6.47 | 12.17 → 11.90 |
| Hyper-V i686 | .26 → .27 | .37 → .40 | .49 → .53 | .65 → .68 | .94 → 1.00 | 1.67 → 1.80 | .48 → .55 | .68 → .82 |
| Hyper-V SSE2 | .25 → .27 | .36 → .44 | .49 → .53 | .61 → .71 | .96 → 1.07 | 1.67 → 1.87 | .45 → .57 | .72 → .88 |
| VirtualBox i686 | 1.09 → 1.19 | 3.31 → 3.04 | 5.42 → 4.88 | 7.92 → 7.70 | 11.46 → 11.32 | 17.32 → 16.08 | 6.14 → 5.94 | 12.75 → 11.91 |
| VirtualBox SSE2 | 1.37 → 1.33 | 3.26 → 2.94 | 6.03 → 5.02 | 8.07 → 7.64 | 12.08 → 11.62 | 16.83 → 16.06 | 6.00 → 6.62 | 11.44 → 11.61 |

VirtualBox one-stream setup including producer creation fell from
55.6 to 18.8 ms on i686 and 52.7 to 20.9 ms on SSE2. Three 128-frame
periods drained in about 10 ms in QEMU and 8 ms on the timed sink.
Across the short trials the per-stream gap counts were 0 → 1 and
1 → 0 in QEMU, zero in Hyper-V and 7 → 5 and 1 → 7 in VirtualBox.
The VirtualBox gaps were in multi-client tests. Keep 512 as the default.

### Hyper-V recheck

The separate boots suggested higher CPU in several short timed trials
and in the i686 clip. In one guest per profile we alternated the matching
old and new libraries and test clients in old, new, new, old order.
All eight 30-second trials showed 900 frames and had zero underruns.
The mean clip CPU was 7.10 → 7.05% on i686 and 6.05 → 6.00% on SSE2.
At 16 streams the two old and two new CPU readings were 1.61, 1.67 →
1.61, 1.58% on i686 and 1.65, 1.61 → 1.58, 1.58% on SSE2. The higher
load did not repeat. Short single-stream readings varied from 0.36 to
0.45%. Treat small differences here as inconclusive.

### Coverage and limits

Both builds passed blocked-writer signal, starvation, pause, clear, tail,
rate and selection checks on emulated HDA. QEMU captured separate left
and right PCM signals. The WAV backend left zero length fields, so the
check used the sample payload. QEMU switched a playing window between
two controllers, including a codec at address 2. QEMU and VirtualBox
recovered after stopping audiod during playback and during pause before
a seek. Hyper-V verified empty enumeration and timed playback.

A separate Pentium III QEMU test module skipped the PCI ID table and
invoked the driver callbacks with active DMA. It rediscovered codec 3,
returned EIO to the old writer and passed the full PCM check after reopen.
The system-wide ACPI sleep path is disabled. See [items 160 and 203](open-items.md)
for physical machine tests, additional routes and remaining limitations.

Installed root grew by 24,740 bytes on i686 and 20,644 on SSE2. ISO
growth was 24,576 and 20,480 bytes respectively. The kernel stayed at
689,844 bytes. Existing size limits are unchanged.

## Reproduce outside CI

Use the [Stage 3H samples](playback-performance.md) and a disposable
image. The recovery test ends the guest mixer twice. Never run it on a
working desktop.

```sh
sh tools/benchmark-video.sh "$build" "$samples" outputs
sh tools/benchmark-video.sh "$build" "$samples" outputs-vhd
```

The first command runs both QEMU controllers, recovery, a mixer sweep
and the 30-second clip. The second stages the off-image tools on a
separate test disk. Start appserver on the test guest and run these
commands individually for a single HDA controller.

```sh
/boot/pcm /dev/audio/hda_*_pcm --signal
/boot/mixcheck --select
/boot/playercheck --recover
/boot/mixcheck --device
/boot/playercheck --sustained
```

For the 48 kHz QEMU comparison use `mixcheck --hda` on a fresh guest
and allow 12 seconds between runs for idle exit. For Hyper-V use
`/boot/mixcheck` and `/boot/mixcheck --player --sustained`.
Check the actual sample rate, frame totals, errors and gaps in the serial
log. A clean VM shutdown alone does not establish a pass.
