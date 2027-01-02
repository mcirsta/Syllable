# Stage 3S — HDA command recovery

A PCM underrun stops the stream. The next write must reprogram its
format, which sends commands to the codec. A missed response during
that restart used to leave the controller marked failed, even when
the interrupt had already consumed the response. A fresh mixer could
then fail to open the same device.

## 3S.1 and 3S.2 — reproduce the failure

The timing build counts codec submissions, response interrupts, matched
replies, format programming attempts and expired waits. It records
the longest submission-to-consumption time in guest microseconds.
These counters accumulate per controller. The driver prints a snapshot
on writer close. They are separate from PCM completion interrupts.
The release module contains neither the counters nor the test hooks.

On the previous timeout path, deliberately withholding a wakeup in
QEMU returned EIO from the first SET_FORMAT on both profiles. Both
logs showed 28 commands, 28 interrupts, 28 replies, one wait expiry
and **zero commands pending**. This demonstrates a false timeout.
The [3R failure](playback-readiness.md) had no command trace, so the
same cause cannot be established for that run.

## 3S.3 — decide from the response

The existing 50 ms semaphore wait remains. The command spinlock
serializes interrupt acknowledgement, the result and the response
ring. On expiry the driver checks for overrun, checks the command
count and consumes unread entries once if a reply is outstanding.
An unsolicited response or one for a different codec cannot retire
the command. A completed command succeeds even if the wakeup was late.
An overrun or other wait error still fails. Command status is separate
from the returned value because zero can be a valid response.

## 3S.4 — bound the reset

Only a genuinely missing stream format command can initiate recovery.
The writer already holds the device mutex. Recovery checks that DMA
stopped, then quiesces the command engines, resets the controller and
rediscovers the codec once. It requires the same codec address, ID,
routes and rates. A suspended, interrupted or errored stream cannot
start this reset. No reset happens inside the interrupt handler.

- During initial setup the driver can program the format one more
  time. There is no existing playback timeline to preserve.
- During an established stream the writer receives EIO. The driver
  marks the old stream interrupted and wakes waiters. The installed
  mixer exits, the on-demand service can open the same controller and
  the player uses its existing one reconnect per open or seek. Raw PCM
  clients have to reopen their own writer.
- Discovery and the startup retry cannot recursively trigger another
  reset. A failed reset, changed endpoint or failed retry leaves the
  controller unavailable until successful rediscovery. Discovery at
  initial boot and whole-system resume are separate paths.

### Fault tests

Each disposable boot suppresses a wakeup, leaves a reply unread,
withholds a command during CLEAR, withholds one during the next open,
then stalls the feeder for 120 ms after one second of real playback
and withholds the restart command. Finally a 128-frame test writer
simulates a silent codec through rediscovery. The test deliberately
leaves this guest without a working device. No test ioctl is exposed.

| Guest | Commands | Reply IRQs | Replies | Longest µs | Player time before / reconnect / after (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| QEMU i686 | 123 | 118 | 118 | 50,478 | 219 / 1,003 / 1,511 |
| QEMU SSE2 | 123 | 118 | 118 | 50,170 | 220 / 1,003 / 1,505 |
| VirtualBox i686 | 501 | 496 | 496 | 50,755 | 240 / 1,010 / 1,518 |
| VirtualBox SSE2 | 501 | 496 | 496 | 50,348 | 236 / 1,010 / 1,519 |

Each run had seven expired waits. Two completed without resetting
the controller, three missing replies led to successful recovery
and two were the original and discovery commands in the permanent
failure case. Each log showed nine format attempts and one mixer
exit with status 1. The times measure media position. They do not measure outage length.
The test requires exactly one player reconnect, the same device,
another 500 ms of audio and a new displayed picture.

One QEMU i686 run during compilation logged controller recovery
but missed the combined audio and fresh-picture deadline. Both
profiles passed without concurrent builds at the same eight-second
limit. Separate QEMU and VirtualBox builds also passed paused and
active suspend/resume on both profiles. These are driver callbacks
on emulated devices. Physical controllers and whole-system sleep
remain in [item 203](open-items.md).

## Reproduce outside CI

Use the [3R fixtures and disposable guest setup](playback-readiness.md).
Use separate configured build directories for each profile and test
variant. The fault sequence expects a fresh boot with a single HDA
controller and no other users of that controller.

```sh
cmake -S system/sys/kernel -B "$fault" -DSYLLABLE_HDA_COMMAND_TEST=ON
sh tools/benchmark-video.sh "$fault" "$samples" commands
PACING_MODE=1920x1080 sh tools/benchmark-video.sh "$fault" "$samples" pacing-vhd
```

Use `tools/benchmark-video.ps1 -Mode commands` with the disposable
VHD, a fresh output directory and the VirtualBox runner. For a
manual guest start appserver and run
`sh /boot/playback-checks.sh device commands`. Save both serial logs.
Use `SYLLABLE_HDA_TIMINGS=ON` alone for diagnostics without injection.
Use `SYLLABLE_HDA_RESUME_TEST=ON` alone for the separate resume test.
Keep all three options OFF for ordinary checks and benchmarks.
Hyper-V uses a private timed output, so it only covers the shared
software paths. No benchmark or injected failure is part of normal CI.
