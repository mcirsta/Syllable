# Off-image. Run benchmarks only on explicit request.
. "${talk%/*}/desktop.sh"
start_server
say 'export LD_LIBRARY_PATH=/boot; /boot/pixels && /boot/videotest --check; echo controls$((42+$?))\n'
expect 'controls42' 60
say '/boot/videotest /boot/sample.mp4; echo player$((42+$?))\n'
expect 'player ready'
push 180 230
point 64 356
press r
expect 'player seek 0'
sleep 0.4
click
expect 'player paused'
shows window
sleep 3
shows hidden
if cmp -s "$work/window.ppm" "$work/hidden.ppm"; then failed="controls did not retract"; fi
point 240 356
sleep 0.4
monitor "mouse_button 1"
point 420 356
monitor "mouse_button 0"
expect 'player seek '
push 616 356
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
if [ "$VIDEO_MODE" = overlay ] || [ "$VIDEO_MODE" = overlay-quick ]; then
    say "/boot/videotest --$VIDEO_MODE; echo bench\$((42+\$?))\n"
    expect 'overlay passed' 600
    expect 'bench42'
elif [ "$VIDEO_MODE" != check ]; then
    arg=
    if [ "$VIDEO_MODE" = quick ]; then arg=quick; fi
    say "/boot/videoref $arg && /boot/videotest --$VIDEO_MODE; echo bench\$((42+\$?))\n"
    expect 'bench42' 480
fi
