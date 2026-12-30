# For image_talk.sh, desktop_test: the system starts with the desktop on the
# screen, as init (../init/init.c) has it: the application server and the
# login window, and once somebody has logged in the registrar, the dock and the
# desktop program. These come back when they end: the dock and the desktop
# program alone, or the registrar with both; the server takes the programs that it showed with it, and the login
# window comes. Logging out closes the programs and brings that window too. A
# server that cannot run leaves a shell on the screen, and the end of that
# shell tries the desktop again. The dock turns the system off. A script in
# the user's folder for it is started with each session.

. "${talk%/*}/desktop.sh"

# terminal NAME: starts it from the dock's menu, System Tools, Terminal, and
# writes the directory it starts in to the file NAME in the user's home
terminal()
{
	push 14 14
	shows $1-menu
	is icon "5 201 80 25" "no menu with three categories and the settings"
	push 60 142
	shows $1-tools
	is icon "140 198 40 18" "no three applications in the category"
	point 160 142
	push 160 208
	say 'until aterm=$(/boot/desk pid aterm); do sleep 0.2; done; echo aterm$((1+1))\n'
	expect "aterm2" 30
	shows $1-window
	is dark "300 300 100 50" "no window of the terminal"
	is front "300 82 200 10" "the terminal has not the keys"
	keys "pwd > $1"
	say "until [ -s /home/syllable/$1 ]; do sleep 0.2; done; echo \"$1: \$(cat /home/syllable/$1)\"\n"
	expect "$1: /home/syllable"
}

# session NAME: logs in and waits until the session is on the screen, with
# the pointer in the corner
session()
{
	keys "syllable"
	again registrar
	again Dock
	desktop $1
}

# started NAME: waits until the server runs anew and the login window is on
# its screen, and logs in
started()
{
	again appserver
	again dlogin
	px=0
	py=0
	asks $1-login
	session $1
}

# opened SCRIPT...: waits until as many have written their name as are given
# here, and looks whether it is just these
opened()
{
	say "until [ \$(wc -l < /home/syllable/opened) -ge $# ]; do sleep 0.2; done 2> /dev/null; echo \$(cat /home/syllable/opened) opened\$((1+1))\\n"
	expect "$* opened2" 30
}

started start
say '/boot/desk snapshot; echo snapshot$((2+$?))\n'
expect 'snapshot2'
terminal first
idle 5 2 appserver registrar Dock desktop

# what a session opens, from the next one on
startup=/home/syllable/Settings/Desktop/Startup
say "ls -d $startup; for i in one two.Disabled .three; do echo '#!/bin/sh' > $startup/\$i; echo \"echo \$i >> /home/syllable/opened\" >> $startup/\$i; chmod 755 $startup/\$i; done\\n"
expect "$startup"

# the dock alone
say 'kill -9 $Dock\n'
again Dock
desktop dock
say '/boot/desk pid aterm; echo "still $(($(/boot/desk pid aterm) - aterm)) $(($(/boot/desk pid appserver) - appserver))"\n'
expect "still 0 0"

# the desktop program alone, which opens nothing again
again desktop
say 'kill -9 $desktop\n'
again desktop
desktop desktop
say 'echo "still $(($(/boot/desk pid Dock) - Dock))"\n'
expect "still 0"

# the registrar, which takes both with it, as they know only the old one, and
# what they have opened
say 'kill -9 $registrar\n'
again registrar
again Dock
again desktop
desktop registrar
opened one

# logging out
say '/boot/desk logout\n'
again dlogin
asks logout
idle 5 2 appserver dlogin
say '/boot/desk pid registrar || echo gone$((1+1))\n'
expect "gone2"
session login
say '/boot/desk pid aterm || echo closed$((1+1))\n'
expect "closed2"
opened one one

# the server
terminal second
say 'kill -9 $appserver\n'
started server
say '/boot/desk pid aterm || echo ended$((1+1))\n'
expect "ended2"

# a server that cannot run
say 'mv /usr/bin/appserver /usr/bin/away; kill -9 $appserver\n'
say 'until grep -q "init: the desktop cannot run" /var/log/messages; do sleep 0.2; done; echo text$((1+1))\n'
expect "text2" 30
say 'for i in dlogin registrar Dock desktop; do /boot/desk pid $i || echo no$i; done; mv /usr/bin/away /usr/bin/appserver\n'
expect "nodlogin"
expect "noregistrar"
expect "noDock"
expect "nodesktop"
keys "tty > /boot/tty"
say 'until [ -e /boot/tty ]; do sleep 0.2; done; echo shell$((1+1))\n'
expect "shell2"
keys "exit"
started back

# Quit, Shutdown
push 14 14
shows menu
is icon "5 201 80 25" "no menu with three categories and the settings"
push 50 216
shows quit
is text "490 360 200 20" "no window to quit"
push 622 427
cut=1
