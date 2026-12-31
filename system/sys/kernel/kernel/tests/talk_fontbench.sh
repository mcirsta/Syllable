. "${talk%/*}/desktop.sh"
start_server
say '/boot/fontbench; echo timed-$((42+$?))\n'
expect 'timed-42' 240
grep -q '^fontbench passed' "$out" || failed="missing font timings"
