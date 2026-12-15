# For image_talk.sh, aclock_test: the clock (apps/utils/aclock), the first
# program of the system with a window, with menus, translations and an icon
# in its own file. And what must not poll does not: a program that waits for
# the application server, the server and the clock are asleep until there is
# something to do, which /boot/desk counts.

. "${talk%/*}/desktop.sh"

# face: prints what the clock shows in the last picture, hands or digits. Only the face with hands has a ring of red dots; how much blue the
# digits have changes with the time, but the two blue hands have less.
face()
{
	tail -n +4 "$picture" | od -An -v -tx1 -w3 | awk '
		$0 == " ff 00 00" { red++ }
		$0 == " 00 00 ff" { blue++ }
		END {
			if (red >= 8) print "hands"
			else if (red == 0 && blue >= 100) print "digits"
			else print "neither: " red + 0 " red and " blue + 0 " blue pixels"
		}'
}

# has WHAT: whether it shows that
has()
{
	face=$(face)
	[ "$face" = "$1" ]
}

# The server is not there yet: the clock waits for it, and a signal ends
# the wait.
say 'aclock &\n'
idle 2 2 aclock
say 'kill $!; wait $!; echo killed $?\n'
expect "killed 143"
say 'aclock & sleep 1; echo again$((1+1))\n'
expect "again2"

start_server
shows clock && { sees has hands || failed="the clock does not show hands: $face"; }

# Once a second the clock draws its hands, and the server does what it says.
# The two need a wait or two for it; the old timer had 200 a second.
idle 10 50 appserver aclock

# the clock's icon, a PNG picture in its own file
say '/boot/desk icon /usr/bin/aclock\n'
expect "icon 48 x 48, 1523 pixels seen"
expect "saved 0, read 0, 48 x 48"
expect "no picture: refused"

# View, Mode, Digital: the places are the same each time, as the window is
# in the middle of the screen
point 624 346
click
point 632 378
click
point 735 376
click
shows digital && { sees has digits || failed="the clock does not show digits: $face"; }

# File, Exit: it saves its settings and ends
point 594 346
click
point 600 362
click
say 'wait %%1; echo ended $?; ls -l /root/Settings/Clock/Settings\n'
expect "ended 0"
wait_gone exit

# nothing to do, nothing done
idle 5 5 appserver

# the next one has the digits at once
say 'aclock &\n'
shows next && { sees has digits || failed="the clock did not keep its settings: $face"; }

# the server closes it, with its menu open, and turns the system off
point 594 346
click
shows open
say '/boot/desk off\n'
cut=1
