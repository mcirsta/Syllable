# Off-image. Run benchmarks only on explicit request.
. "${talk%/*}/desktop.sh"
start_server
say 'export LD_LIBRARY_PATH=/boot; /boot/pixels && /boot/videotest --check; echo controls$((42+$?))\n'
expect 'controls42' 60
say '/boot/videotest /boot/sample.mp4; echo player$((42+$?))\n'
expect 'player ready'
push 180 230
sleep 1
key spc
expect 'player paused'
shows window
press f
expect 'player fullscreen'
sleep 1
shows full
if cmp -s "$work/window.ppm" "$work/full.ppm"; then failed="fullscreen did not change display"; fi
press f
expect 'player window'
key spc
expect 'player resumed'
press r
press q
expect 'player42'
point 1 1
if [ "$VIDEO_MODE" != check ]; then
    arg=
    if [ "$VIDEO_MODE" = quick ]; then arg=quick; fi
    say "/boot/videoref $arg && /boot/videotest --$VIDEO_MODE; echo bench\$((42+\$?))\n"
    expect 'bench42' 480
fi
