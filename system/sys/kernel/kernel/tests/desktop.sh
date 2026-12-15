# For the talks with the application server (talk_window.sh, talk_aclock.sh,
# talk_dock.sh): what starts it, moves QEMU's mouse on its screen and looks
# at the pictures of it.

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

# start_server: starts the application server, back when it has its mice
# and keyboards
start_server()
{
	say '/usr/bin/appserver > /boot/appserver.log 2>&1 &\n'
	expect "# "
	say 'until [ "$(grep -c "^Probe input node" /boot/appserver.log)" = 4 ]; do sleep 0.2; done; sleep 2; echo up$((1+1))\n'
	expect "up2" 60
}

# part FILE "X Y WIDTH HEIGHT": prints the pixels of that place in the
# picture FILE, one in a line, as "ff 00 00" for a red one
part()
{
	set -- "$1" $2
	header=$(head -n 3 "$1" | wc -c)
	row=$(($(sed -n '2s/ .*//p;2q' "$1") * 3))
	tail -c +$((header + $3 * row + 1)) "$1" | head -c $(($5 * row)) | od -An -v -tx1 -w$row |
		awk -v left=$2 -v width=$4 '{
			for (i = left * 3 + 1; i < (left + width) * 3; i += 3)
				print $i, $(i + 1), $(i + 2)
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
