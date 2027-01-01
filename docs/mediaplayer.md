# Stage 3F — native MediaPlayer

Open **Media Player** from the Dock, double-click a supported file,
drop files on the player, or pass paths to `MediaPlayer`. The desktop
registers [these local formats](playback-formats.md), including MP4,
Matroska, WebM, AVI, MPEG, MP3, FLAC, WAV and Ogg. A container can hold
codecs this build cannot decode. Video can play silently without a sound device.
Audio-only playback needs a working output.

## Output and diagnostics

Choose **Tracks → Audio output** to follow the current mixer or request
a specific controller. The player reopens at the current position and
preserves pause. This choice lasts for the window. Device IDs can
change on reboot.

Press **I** for a snapshot of the negotiated PCM format, actual device
ID, period in frames, queued milliseconds, underruns, reconnects and
dropped pictures. During playback the signed difference is the last
displayed picture timestamp minus the audio clock. Negative means the
picture is behind. Physical display and speaker latency are excluded.
There is no background diagnostics timer.

## Using the player

| Input | Action |
| --- | --- |
| O, I | Open files, show file information |
| Space, S, R | Play or pause, stop, restart |
| Left and right | Seek five seconds |
| M, minus and plus | Mute, decrease or increase volume |
| F or double-click the picture | Toggle fullscreen |
| Escape, Q | Leave fullscreen, quit |

Moving the pointer reveals the transport bar. Drag the slider to
preview a time and release to seek. Use Playback to keep controls
visible. The compact audio window keeps them visible and substitutes
Stop for fullscreen. Volume, controls preference and the normal video
window frame survive a restart.

Opening or dropping files replaces the queue. Use Playlist to append,
select or clear entries. N and P step through it. Playback advances at
normal EOF and stops on error. Tracks lists the stream numbers, codecs
and available names or languages. Selecting a stream reopens the file
near the current position and preserves pause. While paused, seeking
or switching video or audio tracks paints one new frame and holds
audio. A burst of preview requests uses the last target. The queue
lasts until exit. See [Stage 3H](playback-performance.md) for the
manual release checks and performance measurements.

## Shared playback and desktop integration

1. **3F.1** — [Playback](../system/sys/include/media/playback.h)
   exposes stream indices, codec details, dimensions, sample rate,
   language, title, artist and duration. Indices are zero-based file
   stream numbers. Pass -1 to let the decoder choose. Copy the file
   information before closing a low-level session.
2. **3F.2** — [VideoView](../system/sys/include/media/videoview.h)
   handles opening, playback, pause, stop, errors and EOF on the same
   interface. Use Load for asynchronous file changes. The worker retires
   the current session and the last pending request wins. Only the
   window thread changes UI state. Close joins for final teardown.
   Audio-only files use the existing audio feeder without a video
   decoder, frame queue or picture bitmaps. Consumed audio advances the
   time display at second boundaries. No polling timer runs in the app.
3. **3F.3–5** — The [ported client](../system/apps/media/mediaplayer)
   keeps the original icon and catalogs. It owns menus, file selection,
   playlist, preferences and fullscreen window policy. It uses the
   [shared controls](video-overlays.md) and [on-demand mixer](audio-mixer.md).
   No private decoder, mixer, media server or additional display copy
   is needed. The player starts only on request.
4. **3F.6** — Follow [the build instructions](cpu-builds.md), including
   `sh tools/fetch-playback.sh "$deps"`. The default image includes
   MediaPlayer, libvideoview.so.1, libplayback.so.1 and the FFmpeg
   notices under /usr/share/doc/ffmpeg. For a minimal image configure
   with `-DSYLLABLE_MEDIAPLAYER=OFF` and omit the FFmpeg download.
   Shared audio remains available. The [approved increase](budgets.md)
   applies to root files and ISO bytes only.

| Installed bytes | i686 | SSE2 |
| --- | ---: | ---: |
| MediaPlayer with resources | 93,864 | 97,960 |
| libvideoview.so.1 | 67,420 | 67,420 |
| libplayback.so.1 | 3,029,024 | 3,311,648 |
| Root increase over 3E | 3,221,961 | 3,508,681 |
| ISO increase over 3E | 3,231,744 | 3,518,464 |

## 3F.7 — manual checks and original Stage 3F measurements

Use two Release builds and a new directory. No benchmark or generated
media runs in normal CTest or CI. The normal image and CPU instruction
checks still cover the installed files.

```sh
samples=$HOME/video-3f-samples
sh tools/playback-samples.sh "$samples" video
for cpu in i686 sse2
do
    build=$HOME/build-$cpu
    sh tools/benchmark-video.sh "$build" "$samples" player
    sh tools/benchmark-video.sh "$build" "$samples" player-vhd
done
```

The first command per profile boots QEMU with HDA and records output.wav.
The second creates a disposable video.vhd. Boot it with two virtual CPUs
as in [Stage 3C](video-presentation.md). Run in the guest shell

```sh
/usr/bin/appserver > /boot/appserver.log 2>&1 &
sleep 4
/boot/mixcheck --player && /boot/mixcheck --video
```

The manual playercheck executable links the real MPWindow and resources
against the installed libraries. It checks metadata and switching between
two AAC tracks in Matroska, pause, volume, mute, fullscreen and restore,
seek, dropped files, automatic advance, rapid replacement, stop and replay,
a truncated input, audio-only mode and two simultaneous playback windows.
It uses the default mixer in QEMU and a private mixer with a timed output
running 2% fast in Hyper-V. The latter measures scheduling and throughput,
without a physical audio endpoint. The original Stage 3E video harness
runs alongside these checks in a separate process.

On QEMU the installed app also passed consecutive launch and exit checks.
Interactive checks covered FileBrowser launch, a command-line playlist,
fullscreen, compact mode, file chooser and volume restoration. The i686
checks also ran on the Pentium II model and with MMX and FXSR disabled.
See [items 159 and 203](open-items.md) for hardware and release follow-up.

## Release measurements

Before is the Stage 3E reference window at `5d03bbac9`. There was no
installed MediaPlayer at that revision. Reference is the same workload
rebuilt against the new libraries. Player runs the ported window including
its menus and event handling. All three use a 640 × 360 picture area,
two virtual CPUs, two-second local H.264/AAC patterns and the mixer.
CPU is the percentage of total guest CPU capacity used during playback,
including the server. First frame starts at file open in the playback
view. It excludes process startup.

### Hyper-V

Medians across three before runs, two rebuilt reference runs and six
player runs per clip, split across two boots in each revision. CPU
readings were rounded to 0.1 percentage point before taking medians.
The player showed all 48, 120 and 60 frames respectively on every run.

| Build | Source | Before CPU % | Reference CPU % | Player CPU % | Player first ms |
| --- | --- | ---: | ---: | ---: | ---: |
| i686 | 160 × 96 at 24 | 1.6 | 1.65 | 1.70 | 15.3 |
| i686 | 720p60 | 14.8 | 15.05 | 15.05 | 41.8 |
| i686 | 1080p30 | 17.3 | 17.35 | 17.45 | 66.0 |
| SSE2 | 160 × 96 at 24 | 1.7 | 1.55 | 1.60 | 15.6 |
| SSE2 | 720p60 | 13.3 | 12.40 | 12.70 | 41.0 |
| SSE2 | 1080p30 | 16.0 | 15.70 | 16.05 | 65.8 |

The largest HD CPU increase over the old reference was 1.7% relative.
Against the rebuilt reference the largest HD increase was 2.4%.
At the smallest size the i686 difference from the old reference was
0.1 percentage point, one reporting increment. Treat the relative
change on that clip cautiously. Window creation from the start of
playercheck took 33–35 ms on first use and 17–20 ms on later runs.
The largest guest free-page decreases sampled 800 ms into playback
were 3,240 KiB, 25,040 KiB and 48,204 KiB for the three sizes. These
are whole-guest snapshots, including caches and decoder buffers.
They cannot establish peak or private memory.

### QEMU TCG with HDA

One before run and medians of three player runs per profile. QEMU is
useful for device and control regressions. It cannot sustain HD playback
on this host. With audio keeping time the old reference and the port
both showed just the first HD frame. Late frames and unneeded
non-reference pictures can be skipped before conversion.

| Build | Source | Before CPU % | Player CPU % | Player first ms | Shown |
| --- | --- | ---: | ---: | ---: | ---: |
| i686 | 160 × 96 at 24 | 28.9 | 29.3 | 131.1 | 48/48 |
| i686 | 720p60 | 88.9 | 88.6 | 330.0 | 1/120 |
| i686 | 1080p30 | 87.3 | 86.2 | 477.9 | 1/60 |
| SSE2 | 160 × 96 at 24 | 29.8 | 30.0 | 129.2 | 48/48 |
| SSE2 | 720p60 | 89.1 | 88.7 | 327.0 | 1/120 |
| SSE2 | 1080p30 | 87.5 | 86.5 | 505.8 | 1/60 |

The initial automatic reveal at every open cost CPU on short clips.
Controls now appear on input unless pinned or playing audio alone.
Both guest types consumed 96,000 audio frames per benchmark file
with zero reported underruns. QEMU captured nonzero stereo samples.
These short synthetic runs do not establish sustained hardware
performance or speaker-to-display latency.
