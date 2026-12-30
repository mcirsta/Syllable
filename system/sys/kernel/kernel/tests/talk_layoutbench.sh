# Manual only. Use the same binaries on both sides of a comparison.
. "${talk%/*}/desktop.sh"
start_server
for n in 10 50 200; do
	say "/boot/layoutbench $n; echo result-\$((42+\$?))\n"
	expect "result-42" 240
	grep -q "^resize$n 7 " "$out" || failed="missing resize$n timings"
done
grep -q '^layout 7 ' "$out" || failed="missing layout timings"
say '/boot/drawbench; echo draw-$((42+$?))\n'
expect 'draw-42' 120
grep -q '^draw 7 ' "$out" || failed="missing drawing timings"
