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
# WORK/test.out. Exit status 0 if every answer came. With BASH_EDITING set
# in the environment, line editing is tried too.
work=$1
talk=$2
shift 2
out=$work/test.out
rm -f "$work/com1.in" "$work/com1.out" "$out"
mkfifo "$work/com1.in" "$work/com1.out" || exit 1
: > "$out"

"$@" -serial "pipe:$work/com1" -serial "file:$work/kernel.log" &
qemu=$!
cat "$work/com1.out" > "$out" &
reader=$!
exec 3> "$work/com1.in"

seen=0		# bytes of the output that expect() has dealt with
failed=""

# expect TEXT [SECONDS]: waits until TEXT comes, after what was seen before
expect()
{
	[ -n "$failed" ] && return 1
	tries=$(( ${2:-20} * 5 ))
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

expect "# " 150

. "$talk"

# the system turns itself off, and QEMU ends with it; a talk that stopped
# QEMU itself, as a power cut, sets cut
[ -z "$cut" ] && say 'poweroff -f\n'
tries=150
while [ -z "$failed" ] && kill -0 $qemu 2> /dev/null
do
	tries=$((tries - 1))
	if [ $tries -eq 0 ]
	then
		failed="the system did not turn itself off"
	fi
	sleep 0.2
done

exec 3>&-
kill $qemu 2> /dev/null
wait $qemu 2> /dev/null
kill $reader 2> /dev/null
if [ -n "$failed" ]
then
	echo "image_talk: $failed" >&2
	exit 1
fi
exit 0
