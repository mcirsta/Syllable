# For image_talk.sh, desktop_test: the system starts with the desktop on the
# screen, as init (../init/init.c) has it: the application server, the
# registrar and the dock, with nothing typed. They come back when they end:
# the dock alone, the registrar with the dock, or all with the server, which
# takes the programs that it showed with it. Logging out closes the programs
# and starts a new session. A server that cannot run leaves a shell on the
# screen, and the end of that shell tries the desktop again. The dock turns
# the system off.

. "${talk%/*}/desktop.sh"

# desktop NAME: waits until the dock is on the screen, with the time in it
desktop()
{
	shows $1
	is plain "200 2 800 26" "no dock"
	is drawn "1205 8 35 16" "no time in the dock"
}

# again PROGRAM: waits until it runs with another process id than the one in
# the shell's variable of its name, which it has then
again()
{
	say "until n=\$(/boot/desk pid $1) && [ \$n != \"\$$1\" ]; do sleep 0.2; done; $1=\$n; echo $1\$((1+1))\\n"
	expect "${1}2" 30
}

# terminal NAME: starts it from the dock's menu, System Tools, Terminal, and
# writes the directory it starts in to the file NAME
terminal()
{
	push 14 14
	shows $1-menu
	is bright "5 137 80 25" "no menu with two categories"
	push 60 78
	shows $1-tools
	is bright "140 70 40 18" "no application in the category"
	push 160 78
	say 'until aterm=$(/boot/desk pid aterm); do sleep 0.2; done; echo aterm$((1+1))\n'
	expect "aterm2" 30
	shows $1-window
	is drawn "110 150 400 250" "no window of the terminal"
	keys "pwd > /boot/$1"
	say "until [ -s /boot/$1 ]; do sleep 0.2; done; echo \"$1: \$(cat /boot/$1)\"\n"
	expect "$1: /root"
}

# started NAME: waits until all of the desktop runs anew, with the pointer in
# the corner, and is on the screen
started()
{
	for program in appserver registrar Dock
	do
		again $program
	done
	px=0
	py=0
	desktop $1
}

started start
terminal first
idle 5 2 appserver registrar Dock

# the dock alone
say 'kill -9 $Dock\n'
again Dock
desktop dock
say '/boot/desk pid aterm; echo "still $(($(/boot/desk pid aterm) - aterm)) $(($(/boot/desk pid appserver) - appserver))"\n'
expect "still 0 0"

# the registrar, which takes the dock with it: the dock knows only the old one
say 'kill -9 $registrar\n'
again registrar
again Dock
desktop registrar

# logging out
say '/boot/desk logout\n'
again Dock
desktop login
say '/boot/desk pid aterm || echo closed$((1+1))\n'
expect "closed2"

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
say 'for i in registrar Dock; do /boot/desk pid $i || echo no$i; done; mv /usr/bin/away /usr/bin/appserver\n'
expect "noregistrar"
expect "noDock"
keys "tty > /boot/tty"
say 'until [ -e /boot/tty ]; do sleep 0.2; done; echo shell$((1+1))\n'
expect "shell2"
keys "exit"
started back

# Quit, Shutdown
push 14 14
shows menu
is bright "5 137 80 25" "no menu with two categories"
push 50 152
shows quit
is bright "560 370 100 40" "no window to quit"
push 622 427
cut=1
