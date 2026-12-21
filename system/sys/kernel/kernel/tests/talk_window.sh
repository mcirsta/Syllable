# For image_talk.sh, window_test: the first program with a window. The
# application server is started from the shell on the serial port, and then
# /boot/window, which prints where its views are on the screen and what
# reaches it. QEMU's mouse and keyboard fill in its text field, press its
# button, move it by its title and close it; the program must end then, and
# its window leave the screen. A second one is killed, and its window must
# leave the screen as well.

. "${talk%/*}/desktop.sh"

# place NAME: prints the X and Y that the program gave for NAME; the
# shell's prompt can be in front of it
place()
{
	tr -d '\r' < "$out" | sed -n "s/.*$1 at //p" | tail -n 1
}

# dark X Y: prints how many pixels of the last picture are dark, as text is,
# in the 200 by 16 pixels around X,Y
dark()
{
	width=$(sed -n 2p "$picture" | cut -d ' ' -f 1)
	tail -n +4 "$picture" | od -An -v -tx1 -w3 | awk -v w="$width" -v x="$1" -v y="$2" \
		'{ i = NR - 1; r = int( i / w ); if ( r >= y + 8 ) exit; if ( r >= y - 8 && i % w >= x - 100 && i % w < x + 100 && /^ [0-3]. [0-3]. [0-3]./ ) n++ } END { print n + 0 }'
}

# text LEAST X Y: whether something is written around X,Y, which takes more
# dark pixels than LEAST; without the window all 3200 are dark
text()
{
	n=$(dark $2 $3)
	[ "$n" -gt $1 ] && [ "$n" -lt 1600 ]
}

# blank X Y: whether nothing is written there
blank()
{
	n=$(dark $1 $2)
	[ "$n" = 0 ]
}

# looks WHAT PLACE: whether the place is the last row of a button, or a corner
# of one that shows the title behind it
looks()
{
	case $1 in
	last)	all "^17 36 54$" "$2" ;;
	corner)	all "^2. 4. 9.$" "$2" ;;
	esac
}

# much: whether much of the last picture is not black, as with a window
much()
{
	n=$(tail -c +20 "$picture" | tr -d '\000' | wc -c)
	[ "$n" -gt 50000 ]
}

# jump X Y: moves the pointer there, all at once: QEMU's mouse sends its first
# four reports, and the rest of the way with what comes next
jump()
{
	[ -n "$failed" ] && return 1
	x=$1
	y=$2
	set --
	while :
	do
		dx=$(step $((x - px)))
		dy=$(step $((y - py)))
		[ $dx = 0 ] && [ $dy = 0 ] && break
		set -- "$@" "mouse_move $dx $dy"
		px=$((px + dx * 3 / 2))
		py=$((py + dy * 3 / 2))
	done
	monitor "$@"
	sleep 0.3
}

start_server

say '/boot/window &\n'
expect "shown" 40
if shows window
then
	sees text 50 $(place text) || failed="no text in the window: $n pixels"
	sees blank $(place field) || failed="the text field is not empty: $n pixels"
fi

# the first click gives the field the keyboard
point $(place field)
click
press "abc"
point $(place button)
if shows typed
then
	x=$(place field)
	sees text 20 $((${x% *} - 49)) ${x#* } || failed="what was typed is not in the text field: $n pixels"
fi
click
expect "pressed: abc"

# a report that has a move and the button: it is pressed where the pointer goes
x=$(place button)
point $((${x% *} - 60)) $((${x#* } + 230))
jump $x
click
expect "pressed: abc"

# the window goes with the pointer, which has the title by the same place; the
# title is 24 pixels high
corner=$(place corner)
point $((${corner% *} + 160)) $((${corner#* } - 9))
monitor "mouse_button 1"
sleep 0.5
point $((px + 90)) $((py + 60))
monitor "mouse_button 0"
sleep 1
lit "$work/moved.ppm" > /dev/null
expect "moved to 290 210"

# Its close button, 24 x 18 pixels at the right end of the title, is drawn in
# its own size: with its last row, and without its corners, which are
# transparent.
left=$((${corner% *} + 90 + 296))
top=$((${corner#* } + 60 - 21))
shows button
is last "$((left + 2)) $((top + 17)) 20 1" "the close button's last row is not there"
is corner "$left $top 1 1" "a corner of the close button is drawn"
push $((left + 12)) $((top + 9))
expect "closed"
expect "end"
wait_gone closed

# a program that is killed cannot say goodbye: the kernel tells the server
say '/boot/window > /boot/second.log & until grep -q shown /boot/second.log; do sleep 0.2; done; echo again$((1+1))\n'
expect "again2" 40
if shows again
then
	sees much || failed="the second window is not on the screen: $n bytes lit"
fi
say 'kill -9 $!; wait $!; echo killed$((1+1))\n'
expect "killed2"
wait_gone killed
say 'kill -0 %%1 && echo alive$((1+1)); cat /boot/appserver.log; echo log$((2+2))\n'
expect "alive2"
expect "log4"
