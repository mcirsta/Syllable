#!/bin/sh
# Types at the bash that init starts on the first serial port of our own
# image, and checks the answers.
#
#   image_talk.sh WORK QEMU-COMMAND...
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

# the tools: toybox, by the links to it
say 'ls /bin/toybox /sbin; cat /etc/motd\n'
expect "/bin/toybox"
expect "init"
expect "Syllable"
say 'cd /tmp && mkdir -p a/b && echo text > a/b/f && cp a/b/f g && mv g h && ls -l h | wc -l && cat h && rm -r a h && ls | wc -l; cd /\n'
expect "1"
expect "text"
expect "0"
say 'echo one two | sed s/one/three/ | tr a-z A-Z | grep -c THREE; uname -s\n'
expect "1"
expect "Syllable"

# the terminal as stty sees it
say 'stty -a\n'
expect "ospeed 115200 baud; rows 25; columns 80"
expect "erase = ^?"
expect "isig icanon iexten echo"

# links, modes and times, which toybox sets by calls relative to a directory
say 'cd /tmp && echo x > f && ln -s f l && readlink l && chmod 640 f && stat -c "mode %%a" f && touch -d @1000000 f && stat -c "time %%Y" f; cd /\n'
expect "f"
expect "mode 640"
expect "time 1000000"
say 'cd /tmp && mkdir d && mv f d/ && [ -e d/f ] && [ ! -e f ] && rm l d/f && rmdir d && ls | wc -l; cd /\n'
expect "0"

# files in memory
say 'echo kept$((1+1)) > /tmp/file && read line < /tmp/file && echo $line\n'
expect "kept2"

# the port is a terminal
say '[ -t 0 ] && [ -t 1 ] && [ -t 2 ] && echo term$((1+1))\n'
expect "term2"

# the erase key
say 'echo abX\177c$((1+1))\n'
expect "abc2"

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

# end of file ends the shell, and init starts another
say 'echo $$ > /tmp/first\n'
expect "# "
say '\004'
expect "logout"
expect "# " 30
say 'read first < /tmp/first; [ $first != $$ ] && echo again$((2+2))\n'
expect "again4"

# the system turns itself off, and QEMU ends with it
say 'poweroff -f\n'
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
