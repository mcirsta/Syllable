# For image_talk.sh, dock_test: the dock (apps/desktop/dock) with the
# registrar, which gives it the applications. The clock is started from the
# menu, has an icon in the dock, is minimized, comes back and comes to the
# front; the menu follows /usr/share/applications; a session ends while the
# menu is open; and the dock turns the system off. The clock that is a plugin
# of the dock shows the time or the date, is set and is taken out. The places are the same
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
# This one has the menu in any case, and not the title of Syllable's icon,
# which comes first on a slow machine
open="5 52 60 40"
# The dock's clock: the time is in its middle, only the date gets to the left
# of it. The last place is a part of its frame, and of the window that sets it.
time="1205 8 35 16"
date="1180 8 22 16"
frame="1180 3 80 3"
prefs="400 320 100 60"

# looks WHAT PLACE: whether the place in the last picture is dark (all
# black), bright, as it was at first (bare), or not (icon), or has black in
# it (drawn) or none (plain)
looks()
{
	case $1 in
	dark)	[ "$(part "$picture" "$2" | grep -vc "^00 00 00$")" = 0 ] ;;
	bright)	[ "$(part "$picture" "$2" | grep -vc "^00 00 00$")" -gt 200 ] ;;
	bare)	[ "$(part "$picture" "$2" | cksum)" = "$(part "$work/dock.ppm" "$2" | cksum)" ] ;;
	icon)	[ "$(part "$picture" "$2" | cksum)" != "$(part "$work/dock.ppm" "$2" | cksum)" ] ;;
	drawn)	[ "$(part "$picture" "$2" | grep -c "^[0-3]. [0-3]. [0-3].$")" -gt 10 ] ;;
	plain)	[ "$(part "$picture" "$2" | grep -c "^[0-3]. [0-3]. [0-3].$")" = 0 ] ;;
	esac
}

# is WHAT PLACE WRONG: waits until the place looks so; WRONG says what is
# wrong if it does not
is()
{
	[ -n "$failed" ] && return 1
	sees looks "$1" "$2" || failed="$3 ($1) in $picture"
}

# ring WHAT: whether the ring of red dots of the clock's face is in the last
# picture
ring()
{
	n=$(part "$picture" "580 352 120 110" | grep -c "^ff 00 00$")
	case $1 in
	seen)	[ "$n" -ge 8 ] ;;
	hidden)	[ "$n" = 0 ] ;;
	esac
}

# clock WHAT: waits until the clock's face is seen, or hidden
clock()
{
	[ -n "$failed" ] && return 1
	sees ring $1 || failed="the clock is not $1, $n red dots in $picture"
}

# dock: takes the picture of the dock with nothing in it
dock()
{
	shows dock
	is bright "0 0 1280 31" "no dock"
	is bright "$first" "no dock"
	is bright "$second" "no dock"
}

# menu NAME WHAT PLACE WHAT PLACE: opens the dock's menu, and again until
# both places look so: the dock gets the applications when the registrar has
# them, and a menu stays as it is while it is open
menu()
{
	[ -n "$failed" ] && return 1
	opened=$((10 * ${SYLLABLE_TEST_TIME_SCALE:-1}))
	while :
	do
		push 14 14
		shows $1
		is bright "$open" "no menu"
		looks "$2" "$3" && looks "$4" "$5" && return 0
		[ -z "$failed" ] && [ $opened -gt 0 ] || break
		opened=$((opened - 1))
		push 600 100
		shows $1
		is dark "$open" "the menu does not close"
	done
	failed=${failed:-"the menu is not as it should be in $picture"}
}

# The first session has 65 applications in 8 categories, and the registrar
# comes after the dock, which waits for nothing.
start_server
# The clock is the only one of the image that stays.
say 'cd /usr/share/applications; rm aterm.desktop\n'
say 'for c in Settings Network Audio Office Development Game System Other; do for i in 1 2 3 4 5 6 7 8; do sed "s/^Name=.*/Name=$c $i/; s/^Categories.*/Categories=$c;/" aclock.desktop > $c$i.desktop; done; done\n'
say 'cd /; echo made$((1+1))\n'
expect "made2" 60
say 'Dock & dock=$!\n'
dock
say 'registrar &\n'

# It ends with the menu and a category open: their windows have to end
# without it. (With few applications a mistake there can go unseen, as the
# memory of the menu is not given back.)
menu full bright "5 260 80 30" bright "$open"
push 60 46
is bright "140 240 80 30" "no eight applications in the category"
say '/boot/desk logout; wait $dock; echo dock ended $?\n'
expect "dock ended 0" 20
wait_gone logout
say 'rm /usr/share/applications/*[1-8].desktop; ls /usr/share/applications; echo only$((1+1))\n'
expect "only2"

# The next one finds the registrar there.
say 'Dock &\n'
dock

# Its clock: a click shows the date, the next one the time again; the menu of
# the right button, Preferences, without the frame, Save
is drawn "$time" "no time in the dock"
is plain "$date" "the time is too long"
push 1220 14
shows date
is drawn "$date" "no date in the dock"
push 1220 14
shows time
is plain "$date" "the date is still in the dock"
is drawn "$frame" "no frame around the clock"
settings()
{
	point 1220 14
	click 2
	shows $1
	is bright "1200 34 70 18" "no menu of the clock"
	push 1235 22
	is bright "$prefs" "no window to set the clock"
}
settings settings
push 382 433
push 573 453
shows saved
is dark "$prefs" "the window to set the clock is still there"
is plain "$frame" "the clock still has its frame"
is drawn "$time" "no time without the frame"
say 'ls /root/Settings/Dock; echo saved$((1+1))\n'
expect "Clock"
expect "saved2"

menu menu bright "$one" dark "$two"

# Other, Clock
push 60 46
shows other
is bright "110 36 60 20" "no application in the category"
push 140 46
shows started
clock seen
is icon "$first" "no icon for the clock"
is bare "$second" "more than one icon"
is dark "5 40 80 90" "the menu is still open"

# the title below the icon while the pointer is on it
point 46 16
shows title
is bright "36 33 26 12" "no title below the icon"
point 46 200
shows away
is dark "36 33 26 12" "the title is still below the icon"

# the window goes away and comes back with a click on its icon
say '/boot/desk minimize; echo small$((1+1))\n'
expect "small2"
shows minimized
clock hidden
is icon "$first" "no icon for the minimized clock"
push 46 16
point 46 200
shows back
clock seen

# the window of About is in front of it, until a click on the clock's icon
menu again bright "$one" dark "$two"
push 50 88
shows about
clock hidden
is icon "$second" "no icon for the window of About"
push 46 16
shows front
clock seen
push 76 16
shows behind
clock hidden
push 784 437
shows closed
clock seen
is bare "$second" "the icon of About is still there"

# With nothing to do only the clock, once a second, does something.
idle 5 2 Dock registrar

# New .desktop files: one for the menu, one that does not want to be there
# and one without its program. While the menu is open it stays as it is.
say 'cd /usr/share/applications\n'
say 'printf "[Desktop Entry]\\nType=Application\\nName=Second\\nExec=\\"/usr/bin/aclock\\" %%%%U\\nCategories=Settings;\\n" > second.desktop\n'
say 'sed "s/Settings/Office/; s/^Type.*/&\\nNoDisplay=true/" second.desktop > hidden.desktop\n'
say 'sed "s/Settings/Game/; s/aclock/nothing/" second.desktop > nothing.desktop\n'
say 'ls; cd /; echo added$((1+1))\n'
expect "added2"
menu more bright "$two" dark "5 177 80 20"
say 'rm /usr/share/applications/second.desktop; echo removed$((1+1))\n'
expect "removed2"
sleep 2
shows open
is bright "$two" "the open menu has changed"
push 600 100
shows shut
is dark "$open" "the menu does not close"
menu fewer bright "$one" dark "$two"
push 600 100
shows shut
is dark "$open" "the menu does not close"

# the close button; what the menu started leaves nothing behind
push 584 331
shows ended
is bare "$first" "the icon of the clock is still there"
say 'while /boot/desk waits 1 aclock; do :; done; echo ended$((1+1))\n'
expect "ended2" 40

# The clock is pulled out of the dock, and goes with its window.
settings pull
point 1220 14
monitor "mouse_button 1"
point 1100 200
monitor "mouse_button 0"
shows pulled
is plain "$time" "the clock is still in the dock"
is dark "$prefs" "its window is still there"

# Quit, Shutdown
menu last bright "$one" dark "$two"
push 50 120
shows quit
is bright "560 370 100 40" "no window to quit"
push 622 427
cut=1
