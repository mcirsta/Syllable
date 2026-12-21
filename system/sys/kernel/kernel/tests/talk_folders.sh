# For image_talk.sh, folders_test: the desktop program (../apps/desktop/desktop)
# and the file browser (../apps/desktop/file_browser), whose windows both are
# libsyllable's view of a folder. A file is opened, renamed, moved, copied,
# replaced and deleted there, what the user may not do is said with the reason,
# and what other programs change is followed. Then desk copies, moves and
# deletes with the same functions, with attributes, links and permissions.
#
# The file browser's window opens in the middle of the screen; its entries are
# 55 pixels apart as long as the names are short, directories first.

. "${talk%/*}/desktop.sh"

# run COMMAND: in the shell on the serial port
run()
{
	say "$1\\n"
	expect "# " 60
}

# holds CONDITION: waits until the shell finds it so
held=0
holds()
{
	held=$((held + 1))
	say "until $1; do sleep 0.2; done; echo held$held-\$((1+1))\\n"
	expect "held$held-2" 30
}

# entries COUNT: waits until the window shows so many, at most 8
entries()
{
	shows folder$1
	is drawn "$((346 + 55 * $1)) 296 38 12" "fewer than $1 entries"
	[ $1 = 8 ] || is plain "$((401 + 55 * $1)) 296 38 12" "more than $1 entries"
}

# open N: opens the entry N, from 0
open()
{
	point $((419 + 55 * $1)) 270
	twice
}

# entry N ITEM: chooses the line ITEM, from 1, of the menu of the entry N
entry()
{
	point $((419 + 55 * $1)) 270
	click 2
	shows menu$1
	is drawn "$((437 + 55 * $1)) 358 50 11" "no menu of the entry $1"
	push $((443 + 55 * $1)) $((262 + 17 * $2))
}

# place: opens the menu of the folder itself
place()
{
	point 700 500
	click 2
	shows place
	is drawn "718 505 60 10" "no menu of the folder"
}

# paste: copies there what is in the clipboard
paste()
{
	place
	point 724 527
	shows paste
	is drawn "842 520 60 10" "no menu to paste"
	point 830 524
	push 880 524
}

# style LINE: chooses how the window shows the folder: 1 icons, 2 list,
# 3 details; style save 269 keeps it so
style()
{
	push 877 220
	shows style
	is drawn "893 236 44 14" "no menu of the views"
	push 910 ${2:-$((191 + 17 * $1))}
}

# program COMMAND NAME: an application that opens text
program()
{
	run "sed 's/^Name=.*/Name=$2/; s/^Exec=.*/Exec=$1/; s/^Categories.*/MimeType=text\\/plain;/' aclock.desktop > $1.desktop"
}

# In the session there are the two directories of the desktop, one for the
# settings and four for what the user makes, which go to make room for these.
again dlogin
asks start
keys "syllable"
again registrar
again Dock
desktop session
run 'cd /usr/share/applications; rm aedit.desktop'
program touch First
program rm Second
run 'cd /home/syllable; rmdir Documents Movies Music Pictures; mkdir dir secret; echo a > aa.txt; echo z > zz.txt; touch -d 2020-01-01 zz.txt; chown syllable:syllable dir *.txt; chmod 700 secret'

# Home on the desktop
point 28 60
twice
again FileBrowser
entries 7

# what others change: the name of a file is the last thing that changes
run 'echo b > b.txt'
entries 8
run 'mv b.txt b2.txt; mv b2.txt dir/b.txt; rm dir/b.txt'
entries 7

# Desktop dir secret Settings Trash aa.txt zz.txt: a new directory, which
# gets another name; a file is dragged into a directory
place
push 724 508
shows name
is drawn "528 373 80 10" "no window for the name"
is front "620 348 60 10" "the window for the name has not the keys"
keys "new"
holds '[ -d new ]'
entries 8
entry 2 3
shows name
is drawn "528 373 20 10" "no window for the new name"
is front "620 348 60 10" "the window for the new name has not the keys"
keys "old"
holds '[ -d old ]'
point 742 270
monitor "mouse_button 1"
point 472 270
monitor "mouse_button 0"
holds '[ -e dir/aa.txt ]'
entries 7

# Desktop dir old secret Settings Trash zz.txt
entry 2 4
holds '[ -d Trash/old ]'
entries 6

# Desktop dir secret Settings Trash zz.txt: a directory that only the super
# user may read
open 2
shows secret
is text "497 363 340 10" "no window that says that it cannot be opened"
is front "420 334 400 10" "the window that says so has not the keys"
keys ""
entries 6

# a copy, then one that replaces nothing, and one that does
entry 5 6
open 1
entries 1
run 'rm dir/aa.txt'
paste
holds 'cmp zz.txt dir/zz.txt'
entries 1
run 'echo new > zz.txt; chown syllable zz.txt'
paste
shows replace
is text "497 363 100 30" "no question whether to replace the file"
is front "450 334 380 10" "the question has not the keys"
keys ""
shows kept
is plain "497 363 100 30" "the question is still there"
run 'cat dir/zz.txt'
paste
shows replace
is text "497 363 100 30" "no question whether to replace the file"
push 658 427
holds 'cmp zz.txt dir/zz.txt'

# a directory where nothing can be written, until it can
run 'rm dir/zz.txt; chmod 555 dir'
paste
shows closed
is text "560 363 100 30" "no window that says that the copy failed"
run 'ls dir; chmod 755 dir'
push 658 427
holds 'cmp zz.txt dir/zz.txt'

# back, up, home; up twice at once, after which it still rests (idle, below)
push 424 220
entries 6
push 455 220
entries 1
push 527 220
entries 6
point 455 220
twice
shows root
is drawn "400 371 38 12" "no second line of entries in /"
push 527 220
entries 6

# the list and the details: the last entry's name, and its type
style 2
is text "424 402 30 12" "no list"
is blank "500 402 60 12" "more than a list"
style 3
is grey "500 402 60 12" "no details"

# the view of a folder can be saved, and is as it was when it is shown again
style save 269
style 1
is plain "424 402 136 12" "no icons again"
key backspace
entries 1
push 527 220
shows again
is grey "500 402 60 12" "the details were not saved"
style 1
is plain "424 402 136 12" "no icons again"
style save 269
entries 6

# deleting, which asks; a file is opened with the first program that knows
# text, and with the other one
entry 5 5
shows delete
is text "597 363 100 10" "no question whether to delete the file"
is front "600 334 140 10" "the question has not the keys"
keys ""
shows deleted
is plain "597 363 100 10" "the question is still there"
run 'touch -d 2020-01-01 zz.txt'
open 5
holds '[ $(stat -c %%Y zz.txt) -gt 1600000000 ]'
entry 5 1
shows with
is text "505 394 60 12" "no window with two programs"
point 720 399
click
push 783 483
holds '[ ! -e zz.txt ]'
entries 5
run 'echo z > zz.txt; chown syllable zz.txt'
entries 6
entry 5 5
shows delete
is text "597 363 100 10" "no question whether to delete the file"
push 742 427
holds '[ ! -e zz.txt ]'

# the trash on the desktop
point 28 135
click 2
push 62 142
shows empty
is text "597 363 100 10" "no question whether to empty the trash"
push 742 427
holds '[ -z "$(ls -A Trash)" ]'

# They only do something when something happens.
idle 5 2 desktop FileBrowser registrar
say 'echo "still $(($(/boot/desk pid FileBrowser) - FileBrowser))"\n'
expect "still 0"

# a tree with attributes, a link and a directory without write permission
run 'mkdir /boot/t; cd /boot/t; mkdir -p a/b a/ro; head -c 300000 /dev/zero | tr "\\\\0" x > a/big; echo small > a/b/small; echo x > a/ro/x; ln -s b/small a/link'
run 'attr a/big note string hello; attr a/b num int32 7; chmod 640 a/big; chmod 555 a/ro'
run '/boot/desk copy /boot/t/c /boot/t/a'
expect "success 1"
say 'cmp a/big c/big && cmp a/b/small c/b/small && readlink c/link; stat -c "%%a %%n" c/big c/ro c/ro/x; attr c/big; attr c/b\n'
expect "b/small"
expect "640 c/big"
expect "555 c/ro"
expect "644 c/ro/x"
expect "note string 5 hello"
expect "num int32 4 7"

# a file that is there is kept or replaced, with its new contents only, and
# what has the name that it uses until then is left alone
say 'echo other > new; echo mine > new.new; for i in keep replace; do /boot/desk $i /boot/t/new /boot/t/a/b/small; cat new; done; ls\n'
expect "success 1"
expect "other"
expect "success 1"
expect "small"
expect "a  c  new  new.new"
run '(/boot/desk replace /boot/t/new /boot/t/a; echo stays$((1+1))) &'
shows instead
is text "497 363 100 30" "no window that says that a directory does not replace a file"
is front "530 334 200 10" "the window that says so has not the keys"
keys ""
expect "stays2"
say 'cat new new.new; rm new.new\n'
expect "small"
expect "mine"

# on this disk and to another one, with the owner; a directory does not go into
# itself
run 'chown syllable c/b/small'
say '/boot/desk move /boot/t/d /boot/t/c; /boot/desk move /tmp/m /boot/t/d; ls; stat -c "%%a %%U %%n" /tmp/m/ro /tmp/m/b/small; cmp a/big /tmp/m/big; attr /tmp/m/b\n'
expect "success 1"
expect "success 1"
expect "a  new"
expect "555 root /tmp/m/ro"
expect "644 syllable /tmp/m/b/small"
run '(/boot/desk copy /boot/t/a/b/in /boot/t/a; echo into it$((1+1))) &'
shows itself
is text "497 363 100 30" "no window that says that it cannot be copied"
is front "580 334 120 10" "the window that says so has not the keys"
keys ""
expect "into it2"
run '(/boot/desk delete /boot/t/a; echo all gone$((1+1))) &'
shows tree
is text "597 363 100 30" "no question whether to delete the directory"
push 742 427
expect "success 1"
expect "all gone2"

# a copy that takes a moment has a window, which can cancel it: it comes after
# the answer to the first question, and the second one waits while it is used
run 'mkdir from to; for i in a b c; do echo new > from/$i; done; echo old > to/a; echo old > to/b'
run '(/boot/desk copy /boot/t/to /boot/t/from; echo cancelled$((1+1))) &'
shows question
is text "497 363 100 30" "no question whether to replace the first file"
push 658 427
shows progress
is text "245 127 42 12" "no window of a copy that takes a moment"
is text "497 363 100 30" "no question whether to replace the second file"
push 266 133
push 510 427
expect "success 0"
expect "cancelled2"
say 'cat to/*; ls to; echo end$((1+1))\n'
expect "new"
expect "old"
expect "a  b"
expect "end2"

# The session takes both with it.
run '/boot/desk logout'
again dlogin
asks logout
say 'for i in desktop FileBrowser; do /boot/desk pid $i || echo no$i; done\n'
expect "nodesktop"
expect "noFileBrowser"
