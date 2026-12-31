# For the talks with the application server (talk_window.sh, talk_crowd.sh,
# talk_aclock.sh, talk_aterm.sh, talk_dock.sh, talk_desktop.sh, talk_login.sh,
# talk_folders.sh, talk_aview.sh, talk_settings.sh, talk_users.sh,
# talk_network.sh, talk_aedit.sh, talk_sysinfo.sh): what starts it, moves QEMU's mouse on its
# screen, looks at the pictures of it and counts what it does.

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

# twice: clicks twice with the left button, at once: with time between them, a
# busy machine could take too long for a double click
twice()
{
	monitor "mouse_button 1" "mouse_button 0" "mouse_button 1" "mouse_button 0"
}

# click [BUTTON]: with the left button, or with the right one, 2
click()
{
	monitor "mouse_button ${1:-1}"
	sleep 0.2
	monitor "mouse_button 0"
	sleep 0.3
}

# push X Y: clicks there
push()
{
	point $1 $2
	click
}

# shows NAME: takes a picture
shows()
{
	[ -n "$failed" ] && return 1
	picture="$work/$1.ppm"
	lit "$picture" > /dev/null
}

# sees CHECK...: whether the command CHECK likes the last picture, or one
# that is taken again in its place, one in some 1.2 seconds: how long something
# takes to come depends on the machine. In Debug on a busy one the desktop took
# more than a minute.
sees()
{
	pictures=$((75 * ${SYLLABLE_TEST_TIME_SCALE:-1}))
	until "$@"
	do
		[ $pictures -gt 0 ] || return 1
		pictures=$((pictures - 1))
		lit "$picture" > /dev/null
	done
}

# wait_gone NAME: waits until nothing but the pointer is on the screen
wait_gone()
{
	shows "$1" || return 1
	sees empty || failed="the window is still on the screen: $n bytes lit"
}

empty()
{
	n=$(tail -c +20 "$picture" | tr -d '\000' | wc -c)
	[ "$n" -gt 0 ] && [ "$n" -lt 2000 ]
}

# start_server: starts the application server, back when it has its mice
# and keyboards
start_server()
{
	say '/usr/bin/appserver > /boot/appserver.log 2>&1 &\n'
	expect "# "
	say 'until [ "$(grep -c "^Probe input node" /boot/appserver.log)" -eq "$(ls /usr/lib/appserver/input | wc -l)" ]; do sleep 0.2; done; sleep 2; echo up$((1+1))\n'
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

# all PATTERN PLACE: whether all pixels of the place in the last picture match
all()
{
	set -- "$1" $2
	[ "$(part "$picture" "$2 $3 $4 $5" | grep -c "$1")" = $(($4 * $5)) ]
}

# looks WHAT PLACE: whether the place in the last picture is dark (all
# black), bright, as it was in dock.ppm (bare), or not (icon), or has black in
# it (drawn) or none (plain), or has black writing in it (text) or grey writing
# (grey) or none at all (blank), or is all red, green or blue, or like a window
# with nothing in it (empty), or like the title of the window that has the keys
# (front) or of one that has not (back). A window that is not drawn yet is
# black, so what is all black is dark, not drawn.
looks()
{
	case $1 in
	dark)	all "^00 00 00$" "$2" ;;
	bright)	[ "$(part "$picture" "$2" | grep -vc "^00 00 00$")" -gt 200 ] ;;
	bare)	[ "$(part "$picture" "$2" | cksum)" = "$(part "$work/dock.ppm" "$2" | cksum)" ] ;;
	icon)	[ "$(part "$picture" "$2" | cksum)" != "$(part "$work/dock.ppm" "$2" | cksum)" ] ;;
	drawn)	part "$picture" "$2" | awk '/^[0-3]. [0-3]. [0-3].$/ { dark++ } END { exit dark <= 10 || NR - dark <= 10 }' ;;
	plain)	all "\(^\| \)[4-9a-f]" "$2" ;;
	text)	looks bright "$2" && looks drawn "$2" ;;
	grey)	[ "$(part "$picture" "$2" | grep -c "^\(9[0-9a]\) \1 \1$")" -gt 10 ] ;;
	blank)	all "^[ef]. [ef]. [ef].$" "$2" ;;
	red)	all "^[ef]. 0. 0.$" "$2" ;;
	green)	all "^0. [ef]. 0.$" "$2" ;;
	blue)	all "^0. 0. [ef].$" "$2" ;;
	empty)	all "^d3 d3 d3$" "$2" ;;
	front)	all "^[2-6]. [4-9]. [89a-d].$" "$2" ;;
	back)	all "^[b-f]. [b-f]. [b-f].$" "$2" ;;
	esac
}

# is WHAT PLACE WRONG: waits until the place looks so; WRONG says what is
# wrong if it does not
is()
{
	[ -n "$failed" ] && return 1
	sees looks "$1" "$2" || failed="$3 ($1) in $picture"
}

# idle SECONDS MOST PROGRAM...: desk counts how often each program goes to
# sleep in SECONDS, until it is no more than MOST times
idle()
{
	say "/boot/desk idle $*; echo counted\$((1+1))\\n"
	expect "counted2" 90 || return 1
	most=$2
	shift 2
	for program
	do
		n=$(tr -d '\r' < "$out" | sed -n "s/.*$program: \([0-9]* threads, waits [0-9]*\)$/\1/p" | tail -n 1)
		[ "${n%% *}" != 0 ] && [ "${n##* }" -le $most ] || failed="$program does not get idle: $n, more than $most"
	done
}

# desktop NAME: waits until the dock is on the screen, with the time in it, and
# the desktop with its icons, the last of which is the terminal's. This picture
# is the one that bare and icon look at.
desktop()
{
	shows $1
	is plain "200 2 800 26" "no dock"
	is drawn "1205 8 35 16" "no time in the dock"
	is text "2 270 56 40" "no icons on the desktop"
	[ -z "$failed" ] && cp "$picture" "$work/dock.ppm"
}

# again PROGRAM: waits until it runs with another process id than the one in
# the shell's variable of its name, which it has then
again()
{
	say "until n=\$(/boot/desk pid $1) && [ \$n != \"\$$1\" ]; do sleep 0.2; done; $1=\$n; echo $1\$((1+1))\\n"
	expect "${1}2" 30
}

# A window gets the keys a moment after it is drawn. What is typed before that
# is lost, or goes to another window, so the talks wait for it with these two
# or with front.

# password: waits until the password of the login window has the cursor
password()
{
	is drawn "506 413 30 14" "no cursor in the login window's password"
}

# behind: waits until the settings, in the middle of the screen, have given the
# keys to the window in front of them. With a third window before that one they
# have long done so: front, on its title, is what says that it has them.
behind()
{
	is back "700 152 100 10" "the settings still have the keys"
}

# asks NAME: waits until the login window is on the screen, with its users
asks()
{
	shows $1
	is plain "600 100 50 50" "no background of the login window"
	is drawn "445 372 110 14" "no users in the login window"
	password
}
