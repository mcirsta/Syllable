# For image_talk.sh, aclock_test: the clock (apps/utils/aclock), the first
# program of the system with a window, with menus, translations and an icon
# in its own file. And what must not poll does not: a program that waits for
# the application server, the server and the clock are asleep until there is
# something to do, which /boot/desk counts.

. "${talk%/*}/desktop.sh"

# face FILE: prints what the clock shows in the picture FILE, hands or
# digits. Only the face with hands has a ring of red dots; how much blue the
# digits have changes with the time, but the two blue hands have less.
face()
{
	tail -n +4 "$1" | od -An -v -tx1 -w3 | awk '
		$0 == " ff 00 00" { red++ }
		$0 == " 00 00 ff" { blue++ }
		END {
			if (red >= 8) print "hands"
			else if (red == 0 && blue >= 100) print "digits"
			else print "neither: " red + 0 " red and " blue + 0 " blue pixels"
		}'
}

# waits PROGRAM: prints what desk counted for PROGRAM last
waits()
{
	tr -d '\r' < "$out" | sed -n "s/.*$1: [0-9]* threads, waits //p" | tail -n 1
}

# no more than MOST waits for PROGRAM
at_most()
{
	[ -n "$failed" ] && return 1
	n=$(waits "$1")
	[ -n "$n" ] && [ "$n" -le "$2" ] || failed="$1 went to sleep \"$n\" times, more than $2"
}

# The server is not there yet: the clock waits for it, and a signal ends
# the wait.
say 'aclock & sleep 2; /boot/desk waits 2 aclock; echo waited$((1+1))\n'
expect "waited2" 40
at_most aclock 2
say 'kill $!; wait $!; echo killed $?\n'
expect "killed 143"
say 'aclock & sleep 1; echo again$((1+1))\n'
expect "again2"

start_server
sleep 2
if [ -z "$failed" ]
then
	n=$(lit "$work/clock.ppm")
	[ "$n" -gt 40000 ] || failed="the clock is not on the screen: $n bytes lit"
fi

# Once a second the clock draws its hands, and the server does what it says.
# The two need a wait or two for it; the old timer had 200 a second.
say '/boot/desk waits 10 appserver aclock; echo counted$((1+1))\n'
expect "counted2" 40
at_most aclock 50
at_most appserver 50

# the clock's icon, a PNG picture in its own file
say '/boot/desk icon /usr/bin/aclock\n'
expect "icon 48 x 48, 1523 pixels seen"
expect "saved 0, read 0, 48 x 48"
expect "no picture: refused"

# View, Mode, Digital: the places are the same each time, as the window is
# in the middle of the screen
before=$(face "$work/clock.ppm")
[ -n "$failed" ] || [ "$before" = hands ] || failed="the clock does not show hands: $before"
point 624 346
click
point 632 378
click
point 735 376
click
sleep 1
lit "$work/digital.ppm" > /dev/null
after=$(face "$work/digital.ppm")
[ -n "$failed" ] || [ "$after" = digits ] || failed="the clock does not show digits: $after"

# File, Exit: it saves its settings and ends
point 594 346
click
point 600 362
click
say 'wait %%1; echo ended $?; ls -l /root/Settings/Clock/Settings\n'
expect "ended 0"
wait_gone "$work/exit.ppm"

# nothing to do, nothing done
say '/boot/desk waits 5 appserver; echo idle$((1+1))\n'
expect "idle2" 40
at_most appserver 5

# the next one has the digits at once
say 'aclock &\n'
sleep 4
lit "$work/next.ppm" > /dev/null
after=$(face "$work/next.ppm")
[ -n "$failed" ] || [ "$after" = digits ] || failed="the clock did not keep its settings: $after"

# the server closes it, with its menu open, and turns the system off
point 594 346
click
sleep 1
lit "$work/open.ppm" > /dev/null
say '/boot/desk off\n'
cut=1
