# For image_talk.sh, aedit_test: the text editor (../apps/utils/aedit). The
# file browser opens a text with it. What is typed, cut, pasted, undone and
# replaced is saved, and the files are looked at: the ends of their lines and
# bytes that are not UTF-8 stay as they were. Several files are open at once,
# a file that is no text is refused, a new one gets its name in the window for
# files, and what is not saved is asked about.
#
# The window is in 96,100 to 705,505, the text from 105,195.

. "${talk%/*}/desktop.sh"

# run COMMAND: in the shell on the serial port
run()
{
	say "$1\\n"
	expect "# " 60
}

# has FILE TEXT: waits until just that is in the file; a backslash is written
# as two
has()
{
	run "printf '$2' > /tmp/want"
	say "until cmp -s $1 /tmp/want; do sleep 0.2; done; echo has\$((1+1))\\n"
	expect "has2" 30
}

again dlogin
asks start
keys "syllable"
again registrar
again Dock
desktop session
run 'cd /home/syllable; rm -r Documents Movies Music Pictures'
run 'printf "one\\r\\ntwo\\r\\n" > a.txt; printf "caf\\351 one, one\\n" > b.txt; printf "a\\000b" > c.txt; chown syllable ?.txt; ls'
expect "c.txt"

# Desktop Settings Trash a.txt b.txt c.txt
point 28 60
twice
again FileBrowser
shows folder
is drawn "616 296 38 12" "no five entries"
point 580 270
twice
again aedit
shows text
is drawn "106 197 22 12" "no first line"
is drawn "106 210 22 12" "no second line"
is front "300 108 300 10" "the editor has not the keys"
keys "zero"
key ctrl-s
has a.txt 'zero\\r\\none\\r\\ntwo\\r\\n'

# cut, pasted twice, undone and redone with its button
key ctrl-a
key ctrl-x
key ctrl-v
key ctrl-v
key ctrl-s
has a.txt 'zero\\r\\none\\r\\ntwo\\r\\nzero\\r\\none\\r\\ntwo\\r\\n'
key ctrl-z
key ctrl-s
has a.txt 'zero\\r\\none\\r\\ntwo\\r\\n'
push 441 165
key ctrl-s
has a.txt 'zero\\r\\none\\r\\ntwo\\r\\nzero\\r\\none\\r\\ntwo\\r\\n'

# A second file: each has a tab now. Its e with an accent is a byte that is no
# UTF-8, which is shown as such, and takes nothing of what follows.
key ctrl-o
shows dialog
is drawn "186 415 56 12" "no window for files"
is front "460 170 80 10" "the window for files has not the keys"
keys "b.txt"
shows tabs
is drawn "100 196 70 12" "no tabs"
is front "300 108 300 10" "the editor has not the keys"
press "new "
key ctrl-s
has b.txt 'new caf\\351 one, one\\n'

# the first one replaced, and the next
key ctrl-r
shows replace
is drawn "350 438 80 10" "no line to replace"
press "one"
key tab
keys "1"
push 580 465
push 580 465
key ctrl-s
has b.txt 'new caf\\351 1, 1\\n'

# a file that is no text
key ctrl-o
shows again
is drawn "186 415 56 12" "no window for files the second time"
is front "460 170 80 10" "the window for files has not the keys"
keys "c.txt"
shows refused
is drawn "309 286 90 12" "no window that says that it is no text"
is front "300 247 200 10" "the window that says so has not the keys"
key ret
shows still
is drawn "100 196 70 12" "no tabs after a file was refused"
is front "300 108 300 10" "the editor has not the keys"

# a new file, which is asked for its name
key ctrl-n
press "fresh"
key ctrl-s
shows name
is drawn "186 415 56 12" "no window for the name"
is front "460 170 80 10" "the window for the name has not the keys"
keys "d.txt"
has d.txt 'fresh'
run 'stat -c "%%a %%U" d.txt'
expect "644 syllable"
shows named
is front "300 108 300 10" "the editor has not the keys"

# what is not saved is asked about: not ended, then ended
press "x"
key ctrl-q
shows asked
is drawn "320 265 200 12" "no question whether to quit"
push 453 383
shows stays
is front "300 108 300 10" "the editor has not the keys"
key ctrl-s
has d.txt 'freshx'
idle 5 2 aedit
key ctrl-q
say 'while /boot/desk pid aedit > /dev/null; do sleep 0.2; done; echo quit$((1+1))\n'
expect "quit2" 30
