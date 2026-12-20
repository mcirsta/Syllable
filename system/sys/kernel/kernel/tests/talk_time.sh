# For image_talk.sh, time_test: the system that Limine started from the
# disk, with /time on its root, which is /boot here, and QEMU's clock
# started at 2031-02-03 04:05:06. The program sets the battery-backed clock
# and the time of day, and tries both as a user.

say 'echo up$((1+1))\n'
expect "up2"
say '/boot/time\n'
expect "start 2031-02-03 04:"
expect "rtc 2031-02-03 04:"
expect "rtc set: done"
expect "rtc now 2032-03-04 05:06"
expect "February 30: Invalid argument"
expect "February 29, 2032: set"
expect "2070: Invalid argument"
expect "another call: Not a tty"
expect "clock 2033-01-01 00:00"
expect "clock: the monotonic clock went on"
expect "after 2038 2040-07-01 00:00"
expect "after 2038: the monotonic clock went on"
expect "a billion nanoseconds: Invalid argument"
expect "the monotonic clock: Invalid argument"
expect "as a user: Operation not permitted"
expect "/dev/misc/rtc as a user: Permission denied"
expect "end 2040-07-01 00:0"
