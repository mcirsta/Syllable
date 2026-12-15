# For image_talk.sh, appserver_test: the system that Limine started from
# the disk, whose root is /boot here. The application server takes the
# screen from the console, finds its fonts and the display driver for the
# frame buffer, and draws the screen: black, as nothing is on it, with the
# mouse pointer in the top left corner. Killed, it gives the screen back,
# and the console draws its text again. The server ignores SIGTERM, as it
# always has.

# lit_outside FILE SIZE: prints how many pixels of the picture FILE are not
# black outside its top left corner of SIZE by SIZE pixels
lit_outside()
{
	width=$(sed -n 2p "$1" | cut -d ' ' -f 1)
	tail -n +4 "$1" | od -An -v -tx1 -w3 | awk -v w="$width" -v s="$2" \
		'$0 != " 00 00 00" { i = NR - 1; if ( i % w >= s || int( i / w ) >= s ) n++ } END { print n + 0 }'
}

say '/usr/bin/appserver > /boot/appserver.log 2>&1 &\n'
expect "# "
# it has drawn the screen once it looks for its input drivers, the last
# thing it does before it waits for messages
say 'until grep -q "input node" /boot/appserver.log; do sleep 0.2; done; cat /boot/appserver.log; echo log$((2+2))\n'
expect "scanned 58 fonts found"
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
say 'kill -9 %%1; wait; echo gone$((1+2))\n'
expect "gone3"
if [ -z "$failed" ]
then
	n=$(lit "$work/back.ppm")
	[ "$n" -gt 100000 ] || failed="the console did not draw again: $n bytes lit"
fi
