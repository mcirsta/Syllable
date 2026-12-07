#!/bin/sh
# Types at the bash that init starts on the first serial port of our own
# image, and checks the answers.
#
#   image_talk.sh WORK QEMU-COMMAND...
#
# QEMU's first serial port is put on a pair of pipes in WORK, the second
# (the kernel log) goes to WORK/kernel.log. What the guest wrote is kept in
# WORK/test.out. Exit status 0 if every answer came.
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

expect "# " 150

say 'echo hello $((6*7))\n'
expect "hello 42"

say '[ -t 0 ] && echo "$PATH $HOME $0"\n'
expect "/sbin:/bin / -bash"

# the places that init links into the boot file system
say 'cd /lib && echo ld-musl*\n'
expect "ld-musl-i386.so.1"
say 'cd /sbin && echo in*\n'
expect "init"
say 'cd /etc && read line < motd && echo $line; cd /\n'
expect "Syllable"

# a program linked with libc.so, and a pipe between two programs
say 'hello one two | hello three four\n'
expect "argv=hello three four"
say 'hello a b; echo status$?\n'
expect "argv=hello a b"
expect "status7"

# files in memory
say 'echo kept$((1+1)) > /tmp/file && read line < /tmp/file && echo $line\n'
expect "kept2"

# the interrupt key ends a loop
say 'while :; do :; done\n'
sleep 1
say '\003'
say 'echo after $?\n'
expect "after 130"

# end of file ends the shell, and init starts another
say 'echo $$ > /tmp/first\n'
expect "# "
say '\004'
expect "logout"
expect "# " 30
say 'read first < /tmp/first; [ $first != $$ ] && echo again$((2+2))\n'
expect "again4"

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
