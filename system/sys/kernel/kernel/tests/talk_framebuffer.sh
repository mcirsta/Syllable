# For image_talk.sh, framebuffer_test: the system that Limine started from
# the disk, with /framebuffer on its root, which is /boot here. The program takes the screen
# from the console, fills it with red and waits for a line; then it makes the
# screen smaller, fills it with blue and waits again, and gives the screen
# back, on which the console draws its text as before.

# pixels FILE COLOUR: takes a picture of the screen into FILE and prints how
# many of its pixels have the colour
pixels()
{
	lit "$1" > /dev/null
	tail -n +4 "$1" | od -An -v -tx1 -w3 | grep -c "$2"
}

say 'echo up$((1+1))\n'
expect "up2"
say '/boot/framebuffer\n'
expect 'driver "framebuffer"'
expect "second open: EBUSY"
expect "remap_area by another user: EPERM"
expect "read-only remap refused a write"
wc=0
if [ "$FB_CACHE" = PAT ]; then wc=1; fi
expect "framebuffer WC $wc"
expect "last page WC $wc"
expect "framebuffer aliases passed"
expect "drawn"
if [ -z "$failed" ]
then
	n=$(pixels "$work/taken.ppm" "ff 00 00")
	# all of a 1280x800 screen, or nearly
	[ "$n" -gt 1000000 ] || failed="the screen is not red while the program has it: $n red pixels"
fi
say '\n'
expect "sizes 1280x800 640x480 800x600 1024x768 "
expect " 2560x1600"
expect "801x600: Invalid argument"
expect "800x600: set"
expect "now 800x600, 3200 bytes a line"
expect "drawn again"
if [ -z "$failed" ]
then
	n=$(pixels "$work/smaller.ppm" "00 00 ff")
	[ "$(size "$work/smaller.ppm")" = "800 600" ] || failed="the screen is not 800x600: $(size "$work/smaller.ppm")"
	[ "$n" = 480000 ] || failed="the smaller screen is not blue: $n blue pixels"
fi
say '\n'
expect "given back"
if [ -z "$failed" ]
then
	n=$(pixels "$work/back.ppm" "00 00 ff\|ff 00 00")
	[ "$(size "$work/back.ppm")" = "1280 800" ] || failed="the console's screen is not 1280x800: $(size "$work/back.ppm")"
	[ "$n" -lt 1000 ] || failed="the console did not draw again: $n red or blue pixels"
	[ "$(lit "$work/back.ppm")" -gt 100000 ] || failed="the console's text is not on the screen again"
fi
if ! grep -q "framebuffer cache: $FB_CACHE " "$work/kernel.log" ||
	grep -Eq 'Could not free mtrr|MTRR descriptors written|TLB flush timeout' "$work/kernel.log"
then
	failed="unexpected framebuffer cache configuration or teardown"
fi
