# For image_talk.sh, sysinfo_test: the system monitor (../apps/utils/slbmgr),
# which the dock's menu starts. Each page is looked at: the system, the drives
# with the root, the devices, the processes and the load. A program of the user
# that never rests is the first one when they are sorted by their load, and is
# ended there. The desktop started it with the session, as what is in the
# user's folder for that.
#
# The window is in 80,60 to 585,515, its tabs at y = 93.

. "${talk%/*}/desktop.sh"

# run COMMAND: in the shell on the serial port
run()
{
	say "$1\\n"
	expect "# " 60
}

again dlogin
asks start
startup=/home/syllable/Settings/Desktop/Startup
run "mkdir -p $startup; printf '#!/bin/sh\\\\nwhile :; do :; done\\\\n' > $startup/busy"
run "chmod 755 $startup/busy; chown -R syllable:syllable /home/syllable"
keys "syllable"
again registrar
again Dock
desktop session
again busy
push 14 14
push 60 142
point 160 142
push 160 176
again SysInfo
shows system
is drawn "94 87 72 12" "no tabs"
is drawn "95 110 400 300" "nothing about the system"

# the root and nothing else
push 190 93
shows drives
is drawn "97 133 50 12" "no volume"
is blank "97 152 460 300" "more than one volume"

push 243 93
shows devices
is drawn "127 137 120 12" "no tree of the devices"
is drawn "150 200 120 12" "no devices"

# The first processes are the kernel, which cannot be ended.
push 308 93
shows processes
is drawn "143 138 40 12" "no processes"
push 200 143
shows kernel
is plain "296 486 72 12" "the kernel can be ended"

# changed PLACE: whether it is not as with the kernel in the first line
changed()
{
	[ "$(part "$picture" "$1" | cksum)" != "$(part "$work/processes.ppm" "$1" | cksum)" ]
}
push 435 122
shows load
[ -n "$failed" ] || sees changed "143 138 60 12" || failed="nothing has a load in $picture"
push 200 143
shows chosen
is drawn "296 486 72 12" "the first process cannot be ended"
push 450 491
say 'while /boot/desk pid busy > /dev/null; do sleep 0.2; done; echo ended$((1+1))\n'
expect "ended2" 30
shows ended
is plain "296 486 72 12" "still a process to end"

# the memory, and two values of it: the more processors, the higher they are
push 390 93
shows performance
is drawn "425 130 4 170" "no memory in use"
is drawn "515 165 52 24" "no size of the memory"
is drawn "515 208 52 32" "no free memory"

# It looks once in a second, and sleeps in between.
idle 5 40 SysInfo
