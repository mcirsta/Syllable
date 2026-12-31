# Manual only. Compare the same completed frame through different paths.
. "${talk%/*}/desktop.sh"
start_server
say '/boot/framebench check; echo checked-$((42+$?))\n'
for picture_name in full partial scroll stream; do
	expect "snapshot $picture_name" 30
	shows "$picture_name"
	say '\n'
done
expect 'checked-42'
cmp "$work/full.ppm" "$work/partial.ppm" || failed="partial frame differs"
cmp "$work/scroll.ppm" "$work/stream.ppm" || failed="streamed frame differs"
if cmp -s "$work/full.ppm" "$work/scroll.ppm"; then failed="scene did not move"; fi

say '/boot/framebench; echo flown-$((42+$?))\n'
expect 'flight ready'
push 180 230
expect 'response mouse'
press w
expect 'response key'
press f
expect 'response fullscreen'
press s
expect 'response flight-key'
key spc
expect 'flight paused'
shows flight
key spc
expect 'flight resumed'
press f
expect 'response window'
press q
expect 'flown-42'
point 1 1

say '/boot/framebench bench; echo timed-$((42+$?))\n'
expect 'framebench passed' 120
expect 'timed-42'
for scene in full partial scroll stream overlap scaled fullscreen hd; do
	grep -q "^frames $scene " "$out" || failed="missing $scene timings"
done
