#!/bin/sh
# Runs a command (QEMU) until PATTERN shows in FILE, or for SECONDS at most,
# and then stops it. With an empty PATTERN it runs for SECONDS.
#
#   run_qemu.sh FILE PATTERN SECONDS command...
file=$1
pattern=$2
seconds=$3
shift 3

"$@" &
pid=$!
while [ "$seconds" -gt 0 ] && kill -0 $pid 2> /dev/null
do
	if [ -n "$pattern" ] && grep -a -q -- "$pattern" "$file" 2> /dev/null
	then
		# let the lines that follow at once arrive too
		sleep 2
		break
	fi
	sleep 1
	seconds=$((seconds - 1))
done
kill $pid 2> /dev/null
wait $pid 2> /dev/null
exit 0
