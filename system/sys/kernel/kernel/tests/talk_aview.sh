# For image_talk.sh, aview_test: the image viewer (../apps/utils/aview). The
# file browser opens a PNG and a JPEG picture with it; then the pictures are
# zoomed, which both the program and the application server do, scrolled, and
# fitted to the window and the window to them. Files that cannot be shown, or
# only in part, and no file at all are no reason to end.
#
# The pictures of desk have blocks of 100 x 100 pixels, red, green and blue in
# turn. The window starts with its picture in 80,123 to 719,515.

. "${talk%/*}/desktop.sh"

# run COMMAND: in the shell on the serial port
run()
{
	say "$1\\n"
	expect "# " 60
}

# menu X LINE: chooses the line, from 1, of the menu of the bar that is at X
menu()
{
	push $1 68
	shows menu
	is drawn "$(($1 + 8)) 98 30 12" "no menu at $1"
	push $(($1 + 20)) $((70 + 17 * $2))
}

# view LINE, size LINE: of the menus View and Size
view()
{
	menu 199 $1
}

size()
{
	menu 234 $1
}

# key NAME: presses that key
key()
{
	monitor "sendkey $1"
	sleep 0.1
}

# wheel COUNT AMOUNT: turns the wheel, down if AMOUNT is -1
wheel()
{
	wheels=$1
	while [ $wheels -gt 0 ]
	do
		monitor "mouse_move 0 0 $2"
		sleep 0.1
		wheels=$((wheels - 1))
	done
}

# quits: with its key, waits until it is gone
quits()
{
	key ctrl-q
	say 'while /boot/desk pid AView > /dev/null; do sleep 0.2; done; echo quit$((1+1))\n'
	expect "quit2" 30
}

again dlogin
asks start
keys "syllable"
again registrar
again Dock
desktop session
run 'cd /home/syllable; rmdir Documents Movies Music Pictures; desk=/boot/desk'
run '$desk picture a.png 900 700; $desk picture b.jpg 900 700; chown syllable ?.*; ls'
expect "a.png"

# Desktop Settings Trash a.png b.jpg: the picture is fitted into the window
point 28 60
twice
again FileBrowser
shows folder
is drawn "616 296 38 12" "no five entries"
point 580 270
twice
again AView
shows png
is red "155 130 40 40" "no first block of the PNG picture"
is green "212 130 40 40" "no second block of the PNG picture"
is blue "604 130 40 40" "no last block of the first row"
is red "155 468 40 40" "no last block of the first column"
is empty "90 130 50 380" "something beside the picture"

# 400%, scrolled with the bar and the wheel; a key scrolls nothing, there is
# no other picture
size 8
shows large
is red "300 200 150 200" "no picture of 400%"
push 711 400
push 711 400
shows down
is green "100 130 300 50" "no end of the second block"
is blue "100 250 300 200" "not scrolled two pages down"
point 400 300
wheel 4 1
shows up
is green "100 130 300 140" "the wheel did not scroll up"
key right
shows still
is green "100 130 300 140" "a key has scrolled"

# 25%, which the program scales
size 2
shows small
is red "291 236 16 16" "no first block of 25%"
is green "316 236 16 16" "no second block of 25%"
is empty "690 130 25 380" "still a scroll bar"
quits

# the JPEG picture, with what was saved: not fitted, so 100%
point 634 270
twice
again AView
shows jpeg
is red "90 130 80 80" "no first block of the JPEG picture"
is green "190 130 80 80" "no second block of the JPEG picture"
is drawn "708 130 10 14" "no scroll bar"

# the window takes the picture's size, and back
view 1
shows window
is blue "890 130 80 80" "the window has not the width of the picture"
is red "790 630 80 80" "the window has not the height of the picture"
quits

# Several pictures: 3 x 2 pixels, one that is too large, one that ends early,
# one that is none, with the keys and the buttons
run 'mkdir more; cd more; cp ../b.jpg 5.jpg; $desk picture 1.png 3 2 1; $desk picture 2.png 33000 33000 1 2; $desk picture 3.png 600 400 100 200; echo none > 4.png'
run 'rm -rf /root/Settings; HOME=/root AView ?.* > /boot/aview.log 2>&1 &'
again AView
shows tiny
is red "398 319 1 1" "no picture of three pixels"
size 1
size 8
shows tiny400
is red "395 316 2 2" "no first pixel at 400%"
is green "399 316 2 2" "no second pixel at 400%"
is blue "399 320 2 2" "no third pixel at 400%"
key right
shows huge
is empty "300 130 380 380" "something of the picture that is too large"
is drawn "220 520 75 12" "no words that it cannot be shown"
view 2
key spc
shows part
is red "110 130 80 80" "no first block of the part of a picture"
is blue "210 230 80 60" "no second row of the part of a picture"
is empty "110 330 500 180" "something where the picture has ended"
key right
shows none
is empty "300 130 380 380" "something of a file that is no picture"
is drawn "220 520 75 12" "no words that it cannot be shown"
push 338 97
shows last
is red "155 130 40 40" "no last picture"
push 156 97
shows first
is red "398 319 1 1" "not the first picture again"
run 'cat /boot/aview.log; echo end of log'

# It only does something when something happens.
idle 5 2 AView
quits

# Without a picture: the menus, and one that is chosen in the window for files.
# (The registrar says nothing about them to root, who is not logged in.)
run 'cd /home/syllable; cp a.png /root; HOME=/root AView > /dev/null 2>&1 &'
again AView
shows nothing
is empty "90 130 600 380" "no window without a picture"
size 8
view 1
view 2
key right
shows without
is empty "300 130 380 380" "something without a picture"
key ctrl-o
shows dialog
is drawn "258 377 52 12" "no window for files"
push 450 384
keys "a.png"
shows chosen
is red "155 130 40 40" "no picture after one was chosen"
quits

# 400% of a picture of 40000 rows, which the server draws
run '$desk picture tall.png 60 40000 30; HOME=/root AView tall.png >> /boot/aview.log 2>&1 &'
again AView
shows line
is empty "90 130 300 380" "no window of the tall picture"
size 8
shows tall
is red "290 130 90 90" "no first block of the tall picture"
is green "410 130 90 90" "no second block of the tall picture"
quits
run 'grep -v "libpng error: the picture is too large" /boot/aview.log || echo silent$((1+1))'
expect "silent2"
