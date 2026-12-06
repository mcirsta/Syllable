#!/bin/sh
# Types at the bash that serial_test.sh starts on the guest's first serial
# port, and checks the answers.
#
#   serial_talk.sh WORK QEMU-COMMAND...
#
# QEMU's first serial port is put on a pair of pipes in WORK, the second
# (the kernel log) goes to WORK/kernel.log. What the guest wrote is kept in
# WORK/test.out. Exit status 0 if every answer came. With BASH_EDITING set
# in the environment, line editing is tried too.
work=$1
shift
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

expect "TEST BEGIN" 150
expect "# " 60

say 'echo hello $((6*7))\n'
expect "hello 42"

say '[ -t 0 ] && [ -t 1 ] && [ -t 2 ] && echo term$((1+1))\n'
expect "term2"

# the erase key
say 'echo abX\177c$((1+1))\n'
expect "abc2"

# a program of the released system asks for the modes
say 'stty -a\n'
expect "speed 115200 baud"
expect " icanon "

# the terminal by its other name
say 'echo devtty$((3+3)) > /dev/tty\n'
expect "devtty6"

# the interrupt key ends a loop
say 'while :; do :; done\n'
sleep 1
say '\003'
say 'echo after $?\n'
expect "after 130"

# the suspend key stops a program, and the shell has it as a job
say 'sleep 30\n'
sleep 1
say '\032'
expect "Stopped"
say 'kill %%1; wait; echo jobs$((1+1))\n'
expect "jobs2"

# a job in the background
say 'sleep 1 & wait; echo background$((2+2))\n'
expect "background4"

# line editing, which only the full bash has: to the start of the line,
# and the line before this one again
if [ -n "$BASH_EDITING" ]
then
	say 'cho edit$((2+2))\001e\n'
	expect "edit4"
	say '\020\n'
	expect "edit4"
fi

# end of file ends the shell
say '\004'
expect "bash ended 0"
expect "TEST END"

exec 3>&-
kill $qemu 2> /dev/null
wait $qemu 2> /dev/null
kill $reader 2> /dev/null
if [ -n "$failed" ]
then
	echo "serial_talk: $failed" >&2
	exit 1
fi
exit 0
