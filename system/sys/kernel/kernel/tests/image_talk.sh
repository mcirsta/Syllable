#!/bin/sh
# Types at the bash that init starts on the first serial port of our own
# system, and checks the answers. TALK is a file of say and expect lines
# (see below) for what is typed between the first prompt and turning the
# system off. It is read by this shell, and may do more than that.
#
#   image_talk.sh WORK TALK QEMU-COMMAND...
#
# QEMU's first serial port is put on a pair of pipes in WORK, the second
# (the kernel log) goes to WORK/kernel.log. What the guest wrote is kept in
# WORK/test.out. Exit status 0 if every answer came. With QEMU_MONITOR set,
# QEMU's monitor is on a pair of pipes as well, for monitor and keys below, and
# WORK/failed.ppm is the screen at the end of a talk that failed.
work=$1
talk=$2
shift 2
out=$work/test.out
rm -f "$work/com1.in" "$work/com1.out" "$out"
mkfifo "$work/com1.in" "$work/com1.out" || exit 1
: > "$out"

if [ -n "$QEMU_MONITOR" ]
then
	rm -f "$work/mon.in" "$work/mon.out"
	mkfifo "$work/mon.in" "$work/mon.out" || exit 1
	set -- "$@" -monitor "pipe:$work/mon"
fi

"$@" -serial "pipe:$work/com1" -serial "file:$work/kernel.log" &
qemu=$!
cat "$work/com1.out" > "$out" &
reader=$!
# a mistake in TALK can end this shell: not without QEMU, which the test
# would wait for
trap 'kill $qemu $reader 2> /dev/null' EXIT
exec 3> "$work/com1.in"
if [ -n "$QEMU_MONITOR" ]
then
	exec 4> "$work/mon.in" 5< "$work/mon.out"
	read -r line <&5	# the monitor's greeting
fi

seen=0		# bytes of the output that expect() has dealt with
busy=0		# when QEMU is done with the last hold(), in seconds
failed=""

# expect TEXT [SECONDS]: waits until TEXT comes, after what was seen before;
# SYLLABLE_TEST_TIME_SCALE in the environment multiplies SECONDS (Debug)
expect()
{
	[ -n "$failed" ] && return 1
	tries=$(( ${2:-20} * 5 * ${SYLLABLE_TEST_TIME_SCALE:-1} ))
	while [ $tries -gt 0 ]
	do
		at=$(tail -c +$((seen + 1)) "$out" | grep -a -b -o -F -- "$1" | head -n 1 | cut -d: -f1)
		if [ -n "$at" ]
		then
			seen=$((seen + at + ${#1}))
			return 0
		fi
		kill -0 $qemu 2> /dev/null || break
		sleep 0.2
		tries=$((tries - 1))
	done
	failed="no \"$1\""
	return 1
}

# say FORMAT: types the text, given as for printf
say()
{
	[ -n "$failed" ] && return 1
	printf "$1" >&3
}

# monitor COMMAND...: gives QEMU's monitor the commands at once, and waits until
# QEMU has them: it ends the line that it writes back for each. On a busy machine
# QEMU stands still at times, and without the wait it would then have what comes
# later at the same moment. Its mouse holds four reports: when these are not read
# yet, it forgets a button that is pressed and let go.
monitor()
{
	[ -n "$failed" ] && return 1
	printf '%s\n' "$@" >&4
	for command
	do
		read -r line <&5
	done
}

# key NAME: presses that key, as QEMU names it, and lets it go at once: when
# QEMU stands still while a key is held, the key comes again
key()
{
	now=$(date +%s)
	[ $busy -gt $now ] && sleep $((busy - now))
	monitor "sendkey $1 1" && sleep 0.2
}

# hold NAME TIME: holds that key, or keys (ctrl-x), for TIME ms or longer. QEMU
# waits so long each time that one goes down or up, and does what comes later
# only then, all at once: that is more than its keyboards hold, so key() waits.
hold()
{
	ends=$(echo "$1" | tr - '\n' | wc -l)
	monitor "sendkey $1 $2" && busy=$(($(date +%s) + ends * 2 * $2 / 1000 + 1))
}

# press TEXT: types TEXT on the keyboard of the machine
press()
{
	[ -n "$failed" ] && return 1
	text=$1
	while [ -n "$text" ]
	do
		char=${text%"${text#?}"}
		text=${text#?}
		case $char in
		[a-z0-9]) key=$char ;;
		[A-Z]) key=shift-$(echo "$char" | tr A-Z a-z) ;;
		' ') key=spc ;;
		'/') key=slash ;;
		'.') key=dot ;;
		'-') key=minus ;;
		'>') key=shift-dot ;;
		'*') key=shift-8 ;;
		*) failed="keys: no key for '$char'"; return 1 ;;
		esac
		key $key || return 1
	done
}

# lit FILE: takes a picture of the screen into FILE and prints how many of
# its bytes are not black
lit()
{
	rm -f "$1"
	monitor "screendump $1"
	tries=25
	while [ ! -s "$1" ] && [ $tries -gt 0 ]
	do
		sleep 0.2
		tries=$((tries - 1))
	done
	sleep 1
	tail -c +20 "$1" | tr -d '\000' | wc -c
}

# size FILE: prints the width and the height of the picture
size()
{
	sed -n '2p;2q' "$1"
}

# keys TEXT: types TEXT and then the return key
keys()
{
	press "$1" && key ret
}

expect "# " 150

. "$talk"

# the system turns itself off, and QEMU ends with it; a talk that stopped
# QEMU itself, as a power cut, sets cut
[ -z "$cut" ] && say 'poweroff -f\n'
tries=$(( 150 * ${SYLLABLE_TEST_TIME_SCALE:-1} ))
while [ -z "$failed" ] && kill -0 $qemu 2> /dev/null
do
	tries=$((tries - 1))
	if [ $tries -eq 0 ]
	then
		failed="the system did not turn itself off"
	fi
	sleep 0.2
done

if [ -n "$failed" ] && [ -n "$QEMU_MONITOR" ] && kill -0 $qemu 2> /dev/null
then
	why=$failed
	failed=""
	lit "$work/failed.ppm" > /dev/null
	failed=$why
fi

trap - EXIT
exec 3>&-
kill $qemu 2> /dev/null
wait $qemu 2> /dev/null
kill $reader 2> /dev/null
if [ -n "$QEMU_MONITOR" ]
then
	exec 4>&- 5<&-
fi
if [ -n "$failed" ]
then
	echo "image_talk: $failed" >&2
	exit 1
fi
exit 0
