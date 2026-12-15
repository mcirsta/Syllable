# For image_talk.sh, window_test: the first program with a window. The
# application server is started from the shell on the serial port, and then
# /boot/window, which prints where its views are on the screen and what
# reaches it. QEMU's mouse and keyboard fill in its text field, press its
# button, move it by its title and close it; the program must end then, and
# its window leave the screen. A second one is killed, and its window must
# leave the screen as well.

# the pointer's place, in pixels: it starts at the top left corner, and the
# server makes each move half as long again (the default speed)
px=0
py=0

# step DISTANCE: prints how far the mouse goes next for DISTANCE pixels
step()
{
	if [ $1 -ge 30 ]; then echo 20
	elif [ $1 -ge 2 ]; then echo 2
	elif [ $1 -le -30 ]; then echo -20
	elif [ $1 -le -2 ]; then echo -2
	else echo 0
	fi
}

# point X Y: moves the pointer to X,Y, or one pixel beside it
point()
{
	[ -n "$failed" ] && return 1
	if [ $# -ne 2 ]
	then
		failed="point: not a place: $*"
		return 1
	fi
	while :
	do
		dx=$(step $(($1 - px)))
		dy=$(step $(($2 - py)))
		[ $dx = 0 ] && [ $dy = 0 ] && break
		monitor "mouse_move $dx $dy" || return 1
		px=$((px + dx * 3 / 2))
		py=$((py + dy * 3 / 2))
		sleep 0.05
	done
	sleep 0.3
}

click()
{
	monitor "mouse_button 1"
	sleep 0.2
	monitor "mouse_button 0"
	sleep 0.3
}

# place NAME: prints the X and Y that the program gave for NAME; the
# shell's prompt can be in front of it
place()
{
	tr -d '\r' < "$out" | sed -n "s/.*$1 at //p" | tail -n 1
}

# dark FILE X Y: prints how many pixels of the picture FILE are dark, as
# text is, in the 200 by 16 pixels around X,Y
dark()
{
	width=$(sed -n 2p "$1" | cut -d ' ' -f 1)
	tail -n +4 "$1" | od -An -v -tx1 -w3 | awk -v w="$width" -v x="$2" -v y="$3" \
		'{ i = NR - 1; r = int( i / w ); if ( r >= y + 8 ) exit; if ( r >= y - 8 && i % w >= x - 100 && i % w < x + 100 && /^ [0-3]. [0-3]. [0-3]./ ) n++ } END { print n + 0 }'
}

# wait_gone FILE: waits until nothing but the pointer is on the screen
wait_gone()
{
	[ -n "$failed" ] && return 1
	for i in 1 2 3 4 5
	do
		n=$(lit "$1")
		[ "$n" -gt 0 ] && [ "$n" -lt 2000 ] && return 0
	done
	failed="the window is still on the screen: $n bytes lit"
}

say '/usr/bin/appserver > /boot/appserver.log 2>&1 &\n'
expect "# "
say 'until [ "$(grep -c "^Probe input node" /boot/appserver.log)" = 4 ]; do sleep 0.2; done; sleep 2; echo up$((1+1))\n'
expect "up2" 60

say '/boot/window &\n'
expect "shown" 40
sleep 2
if [ -z "$failed" ]
then
	lit "$work/window.ppm" > /dev/null
	n=$(dark "$work/window.ppm" $(place text))
	[ "$n" -gt 50 ] || failed="no text in the window: $n pixels"
	n=$(dark "$work/window.ppm" $(place field))
	[ "$n" -eq 0 ] || failed="the text field is not empty: $n pixels"
fi

# the first click gives the field the keyboard
point $(place field)
click
press "abc"
point $(place button)
if [ -z "$failed" ]
then
	lit "$work/typed.ppm" > /dev/null
	x=$(place field)
	n=$(dark "$work/typed.ppm" $((${x% *} - 49)) ${x#* })
	[ "$n" -gt 20 ] || failed="what was typed is not in the text field: $n pixels"
fi
click
expect "pressed: abc"

# the window goes with the pointer, which has the title by the same place;
# the border that the server draws itself has a title 17 pixels high
corner=$(place corner)
point $((${corner% *} + 160)) $((${corner#* } - 9))
monitor "mouse_button 1"
sleep 0.5
point $((px + 90)) $((py + 60))
monitor "mouse_button 0"
sleep 1
lit "$work/moved.ppm" > /dev/null
expect "moved to 290 210"

# its close button, at the left end of the title
point $((${corner% *} + 90 + 4)) $((${corner#* } + 60 - 9))
click
expect "closed"
expect "end"
wait_gone "$work/closed.ppm"

# a program that is killed cannot say goodbye: the kernel tells the server
say '/boot/window > /boot/second.log & until grep -q shown /boot/second.log; do sleep 0.2; done; sleep 2; echo again$((1+1))\n'
expect "again2" 40
if [ -z "$failed" ]
then
	n=$(lit "$work/again.ppm")
	[ "$n" -gt 50000 ] || failed="the second window is not on the screen: $n bytes lit"
fi
say 'kill -9 $!; wait $!; echo killed$((1+1))\n'
expect "killed2"
wait_gone "$work/killed.ppm"
say 'kill -0 %%1 && echo alive$((1+1)); cat /boot/appserver.log; echo log$((2+2))\n'
expect "alive2"
expect "log4"
