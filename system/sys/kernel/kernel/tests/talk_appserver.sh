# For image_talk.sh, appserver_test and appserver_usb_test: the system that
# Limine started from the disk, whose root is /boot here. The application
# server takes the screen and the keyboards from the console, finds its
# fonts, the display driver for the frame buffer and its input drivers, and
# draws the screen: black, as nothing is on it, with the mouse pointer in
# the top left corner. QEMU's monitor then moves the mouse and types: MOVED
# (X,Y) is where the pointer must go to. Killed, the server gives all of it
# back, and the console draws its text again and takes what is typed. The
# server ignores SIGTERM, as it always has.

# lit_outside FILE SIZE: prints how many pixels of the picture FILE are not
# black outside its top left corner of SIZE by SIZE pixels
lit_outside()
{
	width=$(sed -n 2p "$1" | cut -d ' ' -f 1)
	tail -n +4 "$1" | od -An -v -tx1 -w3 | awk -v w="$width" -v s="$2" \
		'$0 != " 00 00 00" { i = NR - 1; if ( i % w >= s || int( i / w ) >= s ) n++ } END { print n + 0 }'
}

# corner FILE: prints X,Y, the left and the top edge of what is not black
# in the picture FILE
corner()
{
	width=$(sed -n 2p "$1" | cut -d ' ' -f 1)
	tail -n +4 "$1" | od -An -v -tx1 -w3 | awk -v w="$width" \
		'$0 != " 00 00 00" { i = NR - 1; x = i % w; if ( n++ == 0 ) { left = x; top = int( i / w ) } if ( x < left ) left = x } END { print left "," top }'
}

# a key that is down on the console when the server takes the keyboards:
# the server gets its release, and the console must not repeat it for ever
monitor "sendkey x $((5000 * ${SYLLABLE_TEST_TIME_SCALE:-1}))"
say '/usr/bin/appserver > /boot/appserver.log 2>&1 &\n'
expect "# "
# it has drawn the screen once it looks for its input drivers, the last
# thing it does before it waits for messages; the mouse's takes a moment
say 'until [ "$(grep -c "^Probe input node" /boot/appserver.log)" -eq "$(ls /usr/lib/appserver/input | wc -l)" ]; do sleep 0.2; done; sleep 2; cat /boot/appserver.log; echo log$((2+2))\n'
expect "scanned 62 fonts found"
expect "Using graphics driver framebuffer"
expect "log4" 60
# nothing turned the pointer on twice
say 'echo warnings$(grep -c "^Warning" /boot/appserver.log)\n'
expect "warnings0"
if [ -z "$failed" ]
then
	n=$(lit "$work/desktop.ppm")
	[ "$n" -gt 50 ] || failed="no pointer on the screen: $n bytes lit"
	n=$(lit_outside "$work/desktop.ppm" 32)
	[ "$n" -eq 0 ] || failed="the screen is not black outside the pointer: $n pixels lit"
fi

# the mouse: 100 to the right and 40 down, a little apart (talk_mouse.sh)
for command in 'mouse_move 20 0' 'mouse_move 20 0' 'mouse_move 20 0' 'mouse_move 20 0' 'mouse_move 20 0' 'mouse_move 0 20' 'mouse_move 0 20'
do
	monitor "$command"
	sleep 0.2
done
if [ -z "$failed" ]
then
	from=$(corner "$work/desktop.ppm")
	lit "$work/moved.ppm" > /dev/null
	to=$(corner "$work/moved.ppm")
	moved=$((${to%,*} - ${from%,*})),$((${to#*,} - ${from#*,}))
	[ "$moved" = "$MOVED" ] || failed="the pointer moved by $moved, not $MOVED"
fi

# the keyboard: the server reads its configuration again for this key, and
# again for each time that it repeats while it is held; not once it is up.
# QEMU sends its keys one after the other, so this comes after the others.
# A program that opens the terminal now does not give the console the
# keyboards back.
say 'stty size < /dev/tty1; echo size$((2+3))\n'
expect "size5"
keys 'echo l>/boot/lost'
monitor "sendkey ctrl-alt-backspace 1500"
say 'loads() { grep -c "^Load config" /boot/appserver.log; }; until [ $(loads) -ge 5 ]; do sleep 0.2; done; sleep 2; n=$(loads); sleep 1; m=$(loads); echo loads $n $m; [ $n = $m ] && echo loaded$((1+1))\n'
expect "loaded2" 40

say 'kill -9 %%1; wait; echo gone$((1+2))\n'
expect "gone3"
if [ -z "$failed" ]
then
	n=$(lit "$work/back.ppm")
	[ "$n" -gt 100000 ] || failed="the console did not draw again: $n bytes lit"
fi
# the console has the keyboard again, and got nothing of what the server did
monitor "sendkey ctrl-u"
sleep 0.5
keys 'echo k>/boot/typed'
say 'until [ -s /boot/typed ]; do sleep 0.2; done; cat /boot/typed; [ -e /boot/lost ] || echo kept$((1+3))\n'
expect "kept4"
