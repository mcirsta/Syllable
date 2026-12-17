# For image_talk.sh, aterm_test: the terminal (apps/utils/aterm). What is
# typed on QEMU's keyboard reaches the shell in it, which writes files that
# the shell on the serial port shows; colors and places are looked at in
# pictures. A word and 30 lines go through the clipboard, the window gets
# larger, a color is set and saved. The terminal ends with its program, with
# its window and with the session. The window opens at the same place each
# time.

. "${talk%/*}/desktop.sh"

# cell COLUMN ROW COLOR: whether this place of the text is all COLOR, as
# "ff.00.00", in the last picture
cell()
{
	n=$(part "$picture" "$((100 + $1 * 7)) $((100 + $2 * 14)) 7 14" | grep -vc "^$3\$")
	[ "$n" = 0 ]
}

# letter COLUMN ROW COLOR: whether something is written there, on COLOR
letter()
{
	! cell $1 $2 $3 && [ "$n" -lt 70 ]
}

# written ROW COLOR: whether the first 20 characters of the row are there,
# on COLOR
written()
{
	n=$(part "$picture" "100 $((100 + $1 * 14)) 140 14" | grep -vc "^$2\$")
	[ "$n" -gt 50 ] && [ "$n" -lt 1000 ]
}

# full COLOR X Y WIDTH HEIGHT: whether this place of the screen is all COLOR
full()
{
	[ "$(part "$picture" "$2 $3 $4 $5" | grep -vc "^$1\$")" = 0 ]
}

# done_with COLOR X Y WIDTH HEIGHT: the other way round
done_with()
{
	! full "$@"
}

# check WHAT WRONG: waits until the command WHAT likes a picture
check()
{
	[ -n "$failed" ] && return 1
	shows "$(printf "$1" | tr -c 'a-z0-9' -)"
	sees $1 || failed="$2 in $picture"
}

# answer FILE TEXT: waits for the file, which has to be TEXT
answer()
{
	say "until [ -s /boot/$1 ]; do sleep 0.2; done; echo \"$1: \$(cat /boot/$1)\"\n"
	expect "$1: $2"
}

# buttons WAIT STATE...: moves the buttons of the mouse
buttons()
{
	wait=$1
	shift
	for state
	do
		monitor "mouse_button $state"
		sleep $wait
	done
}

black="00.00.00"
red="bf.00.00"
green="00.bf.00"
selected="80.80.80"
menu="d7.d7.d7"
window="d3.d3.d3"
white="ff.ff.ff"

start_server
say 'echo "echo \\$\\$ > /boot/pid" > /boot/pidof\n'
# colors and a place on an empty screen, after what is too long: 20 numbers
# and a title of 3000 characters
say 'title=$(head -c 3000 /dev/zero | tr "\\\\0" a)\n'
say 'printf "\\033[1;2;3;4;5;6;7;8;9;10;11;12;13;14;15;16;17;18;19;20m\\033[0m\\033]0;$title\\007\\033]2;Title\\033\\\\\\\\\\033[2J\\033[5;11H\\033[42m \\033[0m\\033[H" > /boot/esc\n'
say 'for i in {1..30}; do echo "line $i of a text that has to go through the clipboard"; done > /boot/lines\n'
say 'aterm 2> /boot/aterm.log & echo made$((1+1))\n'
expect "made2"
check "written 0 $black" "no prompt"

keys "stty size > /boot/size"
answer size "25 80"
keys "cat /boot/esc"
check "cell 10 4 $green" "no green cell"
check "cell 11 4 $black" "more than one green cell"

# a double click takes the word, which is in the first line now
press "echo alpha beta gamma"
check "letter 30 0 $black" "the line is not there"
point 257 107
buttons 0.06 1 0 1 0
check "letter 24 0 $selected" "the word is not selected"
monitor "sendkey ctrl-c"
monitor "sendkey ret"
press "echo "
monitor "sendkey ctrl-v"
keys " > /boot/word"
answer word beta

# the menu of the right button, Settings: a red background, saved
point 300 180
click 2
check "full $menu 380 200 28 8" "no menu"
push 330 206
check "full $window 200 320 180 16" "no window with the settings"
push 579 219
check "full $white 510 290 40 36" "no list of colors"
push 500 253
check "done_with $white 510 290 40 36" "the list of colors does not close"
push 500 330
check "cell 70 20 $red" "the background is not red"

# larger, by the corner of the window, which goes by whole characters
point 677 452
buttons 0.3 1
point 1005 738
buttons 0.5 0
check "cell 120 40 $red" "the window is not larger"
keys "stty size > /boot/larger"
answer larger "45 126"

# 30 lines, more than the pseudo terminal holds
keys "cat /boot/esc /boot/lines"
check "written 30 $red" "no prompt below the lines"
point 101 107
buttons 0.3 1
point 600 513
buttons 0.3 0
check "letter 0 29 $selected" "the lines are not selected"
monitor "sendkey ctrl-c"
keys "cat > /boot/pasted"
say 'until [ -e /boot/pasted ]; do sleep 0.2; done; echo cat$((1+1))\n'
expect "cat2"
monitor "sendkey ctrl-v"
monitor "sendkey ret"
monitor "sendkey ctrl-d"
keys "echo done > /boot/done"
answer "done" "done"
say 'cmp /boot/lines /boot/pasted && echo same$((1+1))\n'
expect "same2"

# with nothing to do it does nothing
idle 5 2 aterm

# the close button; the shell ends as well
keys ". /boot/pidof"
say 'until [ -s /boot/pid ]; do sleep 0.2; done; kill -0 $(cat /boot/pid) && echo there$((1+1))\n'
expect "there2"
push 986 88
say 'wait $!; echo closed$((1+1)); cat /boot/aterm.log\n'
expect "closed2"
say 'while kill -0 $(cat /boot/pid) 2> /dev/null; do sleep 0.2; done; echo gone$((1+1))\n'
expect "gone2"
wait_gone closed

# a program that is not there, with the color that was saved
say 'aterm nothing & echo next$((1+1))\n'
expect "next2"
check "written 0 $red" "no message in red"
monitor "sendkey ret"
say 'wait $!; echo ended $?\n'
expect "ended 0"

# one that ends at once, and the end of the session, which can end the terminal
# before the shell waits for it: then it knows the process but no job any more
say 'aterm true; echo true $?\n'
expect "true 0"
say 'aterm & echo last$((1+1))\n'
expect "last2"
check "written 0 $red" "no prompt"
say '/boot/desk logout; wait $!; echo session ended $?\n'
expect "session ended 0"
wait_gone session
