. "${talk%/*}/desktop.sh"
start_server
say '/boot/damagebench && /boot/drawbench && /boot/layoutbench 50; echo timed-$((42+$?))\n'
expect 'timed-42' 240
for group in damage overlap busy draw resize50 layout; do
	grep -q "^$group 7 " "$out" || failed="missing $group timings"
done
