# Manual only. The client forks before either application starts.
. "${talk%/*}/desktop.sh"
start_server
say '/boot/blendbench && /boot/scalebench && /boot/drawbench; echo timed-$((42+$?))\n'
expect 'timed-42' 240
for group in alpha text duet zoom convert pair draw; do
	grep -q "^$group 7 " "$out" || failed="missing $group timings"
done
