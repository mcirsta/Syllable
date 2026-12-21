# For image_talk.sh, crowd_test: many programs open windows, change their fonts,
# titles, icons and the focus, and end without a goodbye, all at the same time
# (/boot/crowd). The application server's threads must not take away what the
# others still use: it must live, and still open a window at the end. A fault
# of any of them is in the kernel's log, which the test looks through.

. "${talk%/*}/desktop.sh"

seconds=20
start_server
say "/boot/crowd 8 $seconds; echo crowd\$((1+1))\n"
expect "programs came and went, 0 of them badly" $((seconds + 220))
expect "crowd2"
wait_gone crowd
say 'kill -0 %%1 && echo alive$((1+1))\n'
expect "alive2"
say '/boot/crowd 1 0; echo last$((1+1))\n'
expect "1 programs came and went, 0 of them badly" 40
expect "last2"
