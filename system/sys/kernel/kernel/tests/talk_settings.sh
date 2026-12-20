# For image_talk.sh, settings_test: the settings (../apps/utils/settings),
# which the dock's menu starts. Something is changed on each page: after Apply
# it is in force and, for what the application server has, in its file; for
# the dock, not before. Undo shows what is in force, Default what a new
# system has. The keymap is the user's: they have it after the next login, and
# the application server has what is in its file when it starts again. So are
# the types of files and the language, which the registrar has then. A
# resolution is in the file when somebody has said that it can be seen. The
# time and its zone are the system's: the admin service puts them in force,
# after the user's password, which the window asks for once.
#
# The window is in 325,145 to 954,634, its entries on the left, the page's
# controls from 500,170 and the three buttons below them.

. "${talk%/*}/desktop.sh"

# a place of the wallpaper beside the window, and one of the dock at the top
# and at the other edges of the screen, with nothing in them
wallpaper="1000 600 60 60"
top="200 2 800 26"
bottom="200 772 800 26"
right="1252 200 26 400"
# the inner part of the box for the clock
clock="512 256 7 7"

# run COMMAND: in the shell on the serial port
run()
{
	say "$1\\n"
	expect "# " 60
}

# entry NAME Y WHAT PLACE: chooses the entry at Y, whose page looks so
entry()
{
	push 400 $2
	shows $1
	is "$3" "$4" "no page $1"
}

# drag X Y X2 Y2: what is at the first place to the second
drag()
{
	point $1 $2
	monitor "mouse_button 1"
	sleep 0.2
	point $3 $4
	monitor "mouse_button 0"
	sleep 0.3
}

# first: chooses the first line of the list of pictures, which is long
first()
{
	push 530 210
	for page in 1 2 3 4
	do
		monitor "sendkey pgup"
		sleep 0.3
	done
}

default()
{
	push 907 605
}

undo()
{
	push 837 605
}

apply()
{
	push 769 605
}

# saved LINE: waits until the application server's file has the line
saved()
{
	say "until grep -q '^$1\$' /etc/appserver.conf; do sleep 0.2; done 2> /dev/null; echo saved\$((1+1))\\n"
	expect "saved2" 30
}

# typed FILE ANSWER: waits until the registrar says that of the file in /tmp
typed()
{
	say "until USER=syllable /boot/desk type /tmp/$1 | grep -qx '$2'; do sleep 0.2; done 2> /dev/null; echo typed\$((1+1))\\n"
	expect "typed2" 30
}

# holds WRONG CHECK...: waits until CHECK likes the picture; WRONG says what is
# wrong if it does not
holds()
{
	[ -n "$failed" ] && return 1
	wrong=$1
	shift
	sees "$@" || failed="$wrong in $picture"
}

# grey PLACE: whether the place has only greys and no black, as the dock
grey()
{
	part "$picture" "$1" | awk '$1 != $2 || $2 != $3 || /^[0-3]/ { other = 1 } END { exit other || NR == 0 }'
}

# uniform PLACE, varied PLACE: whether the place has one colour, or more
uniform()
{
	[ "$(part "$picture" "$1" | sort -u | wc -l)" = 1 ]
}

varied()
{
	! uniform "$1"
}

# as NAME PLACE: whether the place is as in the picture NAME
as()
{
	[ "$(part "$picture" "$2" | cksum)" = "$(part "$work/$1.ppm" "$2" | cksum)" ]
}

# other NAME PLACE: whether it is not
other()
{
	! as "$@"
}

# zoned NAME: waits until the time zone in force is that one
zoned()
{
	say "until readlink /etc/localtime | grep -q '/$1\$'; do sleep 0.2; done 2> /dev/null; echo zoned\$((1+1))\\n"
	expect "zoned2" 30
}

# dated TEST: waits until the time in seconds passes the shell's TEST, to
# which a is the time before
dated()
{
	say "until [ \$(date +%%s) $1 ]; do sleep 0.2; done; echo dated\$((1+1))\\n"
	expect "dated2" 30
}

# opened NAME: waits for the window, whose list of entries is white at its end
opened()
{
	shows $1
	holds "no window of the settings" all "^ff ff ff$" "340 560 140 60"
}

# window NAME PAGE: opens the settings from the shell
window()
{
	run "Settings $2 > /dev/null 2>&1 &"
	opened $1
}

# resized NAME WIDTH HEIGHT: waits until the screen has that size, for which the
# application server moves the pointer
resized()
{
	[ -n "$failed" ] && return 1
	old=$(size "$picture")
	shows $1
	holds "the screen is not $2x$3" sized "$2 $3"
	px=$((px * $2 / ${old% *}))
	py=$((py * $3 / ${old#* }))
}

sized()
{
	[ "$(size "$picture")" = "$1" ]
}

# closes [X Y]: with the window's button, waits until the program is gone
closes()
{
	push ${1:-938} ${2:-157}
	say 'while /boot/desk pid Settings > /dev/null; do sleep 0.2; done; echo closed$((1+1))\n'
	expect "closed2" 30
}

# logout: with the dock's menu, Quit, and a button of its window
logout()
{
	push 14 14
	shows menu
	is icon "5 201 80 25" "no menu with the settings"
	push 50 216
	shows quit
	is text "490 360 200 20" "no window to quit"
	push 553 427
	again dlogin
}

again dlogin
asks start
keys "syllable"
again registrar
again Dock
desktop session

# the settings are in the menu itself
push 14 14
shows menu
is icon "5 201 80 25" "no menu with the settings"
push 60 110
opened window

# the mouse: with its buttons swapped the right one pushes the program's
entry mouse 495 drawn "520 429 100 12"
push 506 435
apply
saved "MouseSwapButtons *= true"
point 907 605
click 2
point 769 605
click 2
saved "MouseSwapButtons *= false"

# the date and the time: another time zone, which the admin service puts in
# force after the user's password, a wrong one first; a year later, for which
# the window does not ask again; the year as it was, and the zone of a new
# system
run 'a=$(date +%%s)'
entry datetime 229 drawn "712 262 160 12"
push 625 190
shows map
holds "no map of the time zones" varied "600 240 240 140"
push 923 218
shows zones
is text "510 262 80 10" "no list of the time zones"
push 600 264
apply
shows password
is text "505 358 250 12" "no window for the password"
keys "wrong"
shows wrong
is drawn "505 398 140 10" "no word of a wrong password"
keys "syllable"
zoned Pacific/Pago_Pago
push 540 190
push 882 230
apply
dated '-gt $((a + 300 * 86400))'
push 882 239
apply
dated '-lt $((a + 86400))'
default
apply
zoned UTC
# its clock stops when another page is shown
entry mouse2 495 drawn "520 429 100 12"
idle 5 0 Settings

# the types of files: another name for one of the system, which Enter applies
# and Default takes back; a new one, which takes an extension from the other
# and has a program. The keymap is still the American one.
run 'cd /tmp; echo a > a.txt; echo a > a.log; chmod 644 a.*'
typed a.txt "text/plain, Text, /usr/bin/aedit"
entry filetypes 343 drawn "796 232 48 10"
push 560 384
push 920 237
keys " files"
typed a.log "text/plain, Text files, /usr/bin/aedit"
default
apply
typed a.log "text/plain, Text, /usr/bin/aedit"
push 801 573
shows box
is blank "505 387 260 6" "no window for a new type"
keys "text/x-log"
shows added
is blank "668 282 60 60" "the new type is not shown"
push 920 237
press "s"
push 735 388
keys "*.LOG"
typed a.log "text/x-log, New types, "
push 766 537
shows requester
is blank "500 506 200 6" "no window for a program"
push 610 509
keys "/usr/bin/AView"
shows program
is drawn "690 452 60 16" "the program is not shown"
apply
typed a.log "text/x-log, New types, /usr/bin/AView"
typed a.txt "text/plain, Text, /usr/bin/aedit"

# the keyboard: the Belgian keymap, which Undo forgets at first, and another
# delay
entry keyboard 419 drawn "512 238 50 8"
push 540 322
undo
shows undone
holds "Belgian is still selected" all "^ff ff ff$" "640 318 100 8"
push 540 322
drag 605 488 742 488
apply
saved "Keymap *= /usr/share/keymaps/Belgian"
saved "KeyDelay *= [4-7][0-9][0-9]"
push 700 408
keys "qwerty"
shows typed
is drawn "511 403 30 11" "nothing in the field to try the keys"

# the fonts: larger titles
entry font 381 drawn "508 204 40 12"
push 923 286
apply
saved 'DefaultFont: "System/Window" .* 8.50 0.00 0.00'

# the desktop: no picture, the first line of the list, which Undo forgets at
# first, and another one
entry desktop 267 drawn "512 238 40 8"
first
undo
apply
sleep 1
shows kept
is bare "$wallpaper" "the wallpaper is gone, or another"
first
apply
shows none
holds "no desktop without a picture" uniform "$wallpaper"
push 530 226
apply
shows other
is icon "$wallpaper" "the wallpaper is back"
holds "no other wallpaper" varied "$wallpaper"
default
apply
shows back
is bare "$wallpaper" "the wallpaper is not back"

# the dock: at the bottom without its clock, at the right with it
entry dock 305 drawn "524 254 32 10"
push 606 210
shows places
is drawn "508 239 40 10" "no places to choose from"
push 540 244
push 516 259
shows chosen
is bare "$top" "the dock has moved before Apply"
is drawn "1205 8 35 16" "the clock has gone before Apply"
apply
shows low
holds "no dock at the bottom" grey "$bottom"
is icon "$top" "a dock at the top"
is plain "1180 772 90 26" "the clock is still there"
push 606 210
push 540 270
push 516 259
apply
shows right
holds "no dock at the right" grey "$right"
default
apply
shows home
is bare "$top" "no dock at the top"
is drawn "1205 8 35 16" "no clock in the dock"
is drawn "$clock" "the page does not show the clock"

# the clock is pulled out of the dock, which the page shows, and brought back
drag 1220 14 1100 700
shows pulled
is plain "1205 8 35 16" "the clock is still in the dock"
is plain "$clock" "the page still shows the clock"
push 516 259
apply
shows put
is drawn "1205 8 35 16" "the clock is not back"

# the language: German instead of English, with the black of its flag
entry language 457 drawn "724 180 90 10"
push 560 240
push 607 555
push 800 213
push 830 555
shows chosen2
is drawn "728 203 30 4" "German is not the first language"
apply

# the colours: that of the windows opened from now on
entry appearance 191 drawn "509 181 44 10"
push 600 500
apply
saved "Color 00 = 0[0-9][0-9] [01][0-9][0-9] 211 255"
closes
window blue dock
is drawn "524 254 32 10" "no page dock"
holds "the new window has not the new colour" all "^[0-7]. [0-9a-c]. d3$" "520 500 300 60"
entry again 191 drawn "509 181 44 10"
default
apply
saved "Color 00 = 211 211 211 255"
closes

# the screen: a resolution that the driver does not have is refused, and
# everything stays where it is
window screen screen
is drawn "510 205 70 10" "no page screen"
say '/boot/desk mode 801 600\n'
expect "1280x800, refused" 30
expect "# "
shows refused
holds "the screen is not as it was" as screen "0 30 1280 770"
# 800x600, the second in the list, for which the window, too far to the right
# and below, comes in. Without an answer it goes again.
push 634 210
push 560 243
apply
resized asked 800 600
is drawn "250 262 270 10" "no question after the change"
resized unanswered 1280 800
push 479 175
push 405 208
push 614 570
resized asked2 800 600
is drawn "250 262 270 10" "no question after the second change"
push 543 327
saved "Resolution *= 800 600"
# the one of a new system
push 752 572
push 614 570
resized asked3 1280 800
is drawn "492 362 270 10" "no question after the third change"
push 784 427
saved "Resolution *= 1280 800"
closes 783 122

# the password with the keymap chosen in the session
logout
asks logout
keys "syllqble"
again registrar
again Dock
desktop again
typed a.log "text/x-log, New types, /usr/bin/AView"
run 'USER=syllable /boot/desk applications | grep /Settings'
expect "Einstellungen, /usr/bin/Settings"

# The application server has the larger titles and the delays from its file
# when it starts again, and the resolution, if the driver has it, which may
# not be so when the disk is in another machine
# restarts RESOLUTION: the server, with that in its file
restarts()
{
	run "sed -i 's/^Resolution .*/Resolution = $1/' /etc/appserver.conf"
	run 'kill -9 $(/boot/desk pid appserver)'
	again dlogin
}

restarts "1024 768"
resized known 1024 768
restarts "1111 222"
resized unknown 1280 800
asks restarted
# the new one has its pointer in the corner
px=0
py=0
keys "syllqble"
again registrar
again Dock
desktop last
# the programs of the user are in German: the name of the entry for the fonts
run "HOME=/home/syllable Settings language > /dev/null 2>&1 &"
opened german
holds "the texts are English" other filetypes "370 376 60 12"
closes
window dock2 dock
is drawn "524 254 32 10" "no page dock"
holds "the title is not as it was" as blue "360 151 150 14"
entry keyboard2 419 drawn "512 238 50 8"
holds "the delays are not as they were" as typed "505 440 430 140"

# With nothing to do it sleeps.
idle 5 0 Settings
