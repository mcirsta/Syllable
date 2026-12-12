# For image_talk.sh, framebuffer_test: the system that Limine started from
# the disk, with /framebuffer on its root, which is /boot here. The program takes the screen
# from the console, fills it with red and waits for a line; then it gives
# the screen back, and the console draws its text again.

# red FILE: takes a picture of the screen into FILE and prints how many of
# its pixels are pure red
red()
{
	lit "$1" > /dev/null
	tail -n +4 "$1" | od -An -v -tx1 -w3 | grep -c "ff 00 00"
}

say 'echo up$((1+1))\n'
expect "up2"
say '/boot/framebuffer\n'
expect 'driver "framebuffer"'
expect "second open: EBUSY"
expect "remap_area by another user: EPERM"
expect "drawn"
if [ -z "$failed" ]
then
	n=$(red "$work/taken.ppm")
	# all of a 1280x800 screen, or nearly
	[ "$n" -gt 1000000 ] || failed="the screen is not red while the program has it: $n red pixels"
fi
say '\n'
expect "given back"
if [ -z "$failed" ]
then
	n=$(red "$work/back.ppm")
	[ "$n" -lt 1000 ] || failed="the console did not draw again: $n red pixels"
	[ "$(lit "$work/back.ppm")" -gt 100000 ] || failed="the console's text is not on the screen again"
fi
