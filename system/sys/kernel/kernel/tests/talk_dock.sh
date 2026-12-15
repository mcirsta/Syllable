# For image_talk.sh, dock_test: the dock (apps/desktop/dock) with the
# registrar, which gives it the applications. The clock is started from the
# menu, has an icon in the dock, is minimized, comes back and comes to the
# front; the menu follows /usr/share/applications; a session ends while the
# menu is open; and the dock turns the system off. The places are the same
# each time: the dock is at the top, its icons are 30 pixels apart, and
# windows open in the middle of the screen.

. "${talk%/*}/desktop.sh"

# The icons' places in the dock: Syllable's is the first
first="34 4 24 24"
second="64 4 24 24"
# The menu has About and Quit; each category makes it 32 pixels longer, the
# first with a separator. These places are in the menu only with one and
# with two.
one="5 105 80 25"
two="5 145 80 20"

# shows NAME: takes a picture
shows()
{
	[ -n "$failed" ] && return 1
	picture="$work/$1.ppm"
	lit "$picture" > /dev/null
}

# is WHAT PLACE WHERE: in the last picture, the place is dark (all black),
# bright, as it was at first (bare), or not (icon)
is()
{
	[ -n "$failed" ] && return 1
	case $1 in
	dark)	[ "$(part "$picture" "$2" | grep -vc "^00 00 00$")" = 0 ] ;;
	bright)	[ "$(part "$picture" "$2" | grep -vc "^00 00 00$")" -gt 200 ] ;;
	bare)	[ "$(part "$picture" "$2" | cksum)" = "$(part "$work/dock.ppm" "$2" | cksum)" ] ;;
	icon)	[ "$(part "$picture" "$2" | cksum)" != "$(part "$work/dock.ppm" "$2" | cksum)" ] ;;
	esac || failed="$3 ($1) in $picture"
}

# clock WHAT: whether the ring of red dots of the clock's face can be seen
clock()
{
	[ -n "$failed" ] && return 1
	n=$(part "$picture" "580 352 120 110" | grep -c "^ff 00 00$")
	case $1 in
	seen)	[ "$n" -ge 8 ] ;;
	hidden)	[ "$n" = 0 ] ;;
	esac || failed="the clock is not $1, $n red dots in $picture"
}

# push X Y: clicks there
push()
{
	point $1 $2
	click
	sleep 1
}

# The first session has 65 applications in 8 categories, and the registrar
# comes after the dock, which waits for nothing.
start_server
say 'cd /usr/share/applications\n'
say 'for c in Settings Network Audio Office Development Game System Other; do for i in 1 2 3 4 5 6 7 8; do sed "s/^Name=.*/Name=$c $i/; s/^Categories.*/Categories=$c;/" aclock.desktop > $c$i.desktop; done; done\n'
say 'cd /; echo made$((1+1))\n'
expect "made2" 60
say 'Dock & dock=$!\n'
sleep 4
shows dock
is bright "0 0 1280 31" "no dock"
say 'registrar &\n'
sleep 5

# It ends with the menu and a category open: their windows have to end
# without it. (With few applications a mistake there can go unseen, as the
# memory of the menu is not given back.)
push 14 14
push 60 46
shows full
is bright "5 260 80 30" "no eight categories"
is bright "140 240 80 30" "no eight applications in the category"
say '/boot/desk logout; wait $dock; echo dock ended $?\n'
expect "dock ended 0" 20
wait_gone "$work/logout.ppm"
say 'rm /usr/share/applications/*[1-8].desktop; ls /usr/share/applications; echo only$((1+1))\n'
expect "only2"

# The next one finds the registrar there.
say 'Dock &\n'
sleep 4
shows dock
is bright "0 0 1280 31" "no dock"

push 14 14
shows menu
is bright "$one" "no application in the menu"
is dark "$two" "more than one category in the menu"

# Other, Clock
push 60 46
push 140 46
sleep 4
shows started
clock seen
is icon "$first" "no icon for the clock"
is bare "$second" "more than one icon"
is dark "5 40 80 90" "the menu is still open"

# the title below the icon while the pointer is on it
point 46 16
sleep 1
shows title
is bright "36 33 26 12" "no title below the icon"
point 46 200
sleep 1
shows away
is dark "36 33 26 12" "the title is still below the icon"

# the window goes away and comes back with a click on its icon
say '/boot/desk minimize; echo small$((1+1))\n'
expect "small2"
sleep 1
shows minimized
clock hidden
is icon "$first" "no icon for the minimized clock"
push 46 16
point 46 200
sleep 1
shows back
clock seen

# the window of About is in front of it, until a click on the clock's icon
push 14 14
push 50 88
sleep 1
shows about
clock hidden
is icon "$second" "no icon for the window of About"
push 46 16
shows front
clock seen
push 76 16
push 784 437
shows closed
clock seen
is bare "$second" "the icon of About is still there"

# With nothing to do only the clock, once a second, does something.
say '/boot/desk waits 5 Dock registrar; echo idle$((1+1))\n'
expect "idle2" 40
at_most Dock 2
at_most registrar 2

# New .desktop files: one for the menu, one that does not want to be there
# and one without its program. While the menu is open it stays as it is.
say 'cd /usr/share/applications\n'
say 'printf "[Desktop Entry]\\nType=Application\\nName=Second\\nExec=\\"/usr/bin/aclock\\" %%%%U\\nCategories=Settings;\\n" > second.desktop\n'
say 'sed "s/Settings/Office/; s/^Type.*/&\\nNoDisplay=true/" second.desktop > hidden.desktop\n'
say 'sed "s/Settings/Game/; s/aclock/nothing/" second.desktop > nothing.desktop\n'
say 'ls; cd /; echo added$((1+1))\n'
expect "added2"
sleep 2
push 14 14
shows more
is bright "$two" "the new application is not in the menu"
is dark "5 177 80 20" "an application too many in the menu"
say 'rm /usr/share/applications/second.desktop; echo removed$((1+1))\n'
expect "removed2"
sleep 2
shows open
is bright "$two" "the open menu has changed"
push 600 100
push 14 14
shows fewer
is bright "$one" "the menu has lost its application"
is dark "$two" "the removed application is still in the menu"
push 600 100

# the close button; what the menu started leaves nothing behind
push 584 331
shows ended
is bare "$first" "the icon of the clock is still there"
say '/boot/desk waits 1 aclock; echo ended$((1+1))\n'
expect "aclock: 0 threads" 40
expect "ended2"

# Quit, Shutdown
push 14 14
push 50 120
sleep 1
shows quit
push 622 427
cut=1
