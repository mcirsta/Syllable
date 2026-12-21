# For image_talk.sh, login_test: the login window (../apps/utils/dlogin) and
# the session of a normal user, which init (../init/init.c) starts as that
# user. The user of the image is selected at first, later who logged in last.
# A wrong password is refused. The terminal shows what the user may not do,
# and that they have a home. A keymap is chosen for root, who has it again
# at the next login. The login window turns the system off.

. "${talk%/*}/desktop.sh"

# terminal NAME: starts it from the dock's menu, System Tools, Terminal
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
	shows $1-window
	is dark "300 300 100 50" "no window of the terminal"
	is front "300 82 200 10" "the terminal has not the keys"
}

# quit BUTTON-PLACE: the dock's menu, Quit, and a button of its window
quit()
{
	push 14 14
	shows menu
	is icon "5 201 80 25" "no menu with three categories and the settings"
	push 50 216
	shows quit
	is text "490 360 200 20" "no window to quit"
	push $1 $2
}

# nobody is in: neither the dock nor the registrar runs
again dlogin
asks start
say 'for i in registrar Dock; do /boot/desk pid $i || echo no$i; done\n'
expect "noregistrar"
expect "noDock"

# a wrong password
keys "wrong"
shows wrong
is drawn "620 360 100 16" "no window that says that the password is wrong"
is front "620 332 80 12" "the window that says so has not the keys"
keys ""
shows empty
is plain "515 416 60 10" "the wrong password is still there"
password
say '/boot/desk pid Dock || echo still$((1+1))\n'
expect "still2"

# the normal user's session
say 'echo "exec 2>&1; id; pwd; cat /etc/shadow; echo a > /etc/none; ls /root; echo a > /boot/none; head -c 1 /dev/disk/ata/hda/raw; format afs none /dev/null; logger a message; echo the end" > /boot/look\n'
keys "syllable"
again Dock
desktop session
terminal user
keys "sh /boot/look > looked"
say 'until grep -q "the end" /home/syllable/looked; do sleep 0.2; done; cat /home/syllable/looked\n'
expect "uid=1000(syllable) gid=1000(syllable) groups=1000(syllable)"
expect "/home/syllable"
expect "/etc/shadow: Permission denied"
expect "/etc/none: Permission denied"
expect "/root: Permission denied"
expect "/boot/none: Permission denied"
expect "/raw: Permission denied"
expect "format: afs: Operation not permitted"
expect "the end"
say 'stat -c "%%a %%U:%%G %%n" /home/syllable /home/syllable/* /etc/shadow\n'
expect "700 syllable:syllable /home/syllable"
expect "700 syllable:syllable /home/syllable/Documents"
expect "700 syllable:syllable /home/syllable/Movies"
expect "700 syllable:syllable /home/syllable/Music"
expect "700 syllable:syllable /home/syllable/Pictures"
expect "700 syllable:syllable /home/syllable/Settings"
expect "644 syllable:syllable /home/syllable/looked"
expect "600 root:root /etc/shadow"
say 'until grep -q "syllable: a message" /var/log/messages; do sleep 0.2; done; echo logged$((1+1))\n'
expect "logged2"

# logging out, and the super user, with the Belgian keymap
quit 553 427
again dlogin
asks logout
say 'stat -c "%%a %%U %%n" /home/syllable/Desktop /home/syllable/Trash\n'
expect "700 syllable /home/syllable/Desktop"
expect "700 syllable /home/syllable/Trash"
push 469 350
push 730 445
shows keymaps
# (the place is beside the date and the pointer; what is typed while the list
# is open goes to the list)
is drawn "640 485 60 120" "no list of keymaps"
push 620 557
shows keymap
is plain "640 485 60 120" "the list of keymaps is still open"
password
keys "root"
again Dock
desktop root
terminal root
keys "touch qwerty"
say 'until [ -e /root/azerty ]; do sleep 0.2; done; echo typed$((1+1))\n'
expect "typed2"

# the last one is selected, and has the keymap that they had, also when the
# system has another one
quit 553 427
again dlogin
asks last
keys "root"
again Dock
desktop again
terminal again
keys "touch aqua"
say 'until [ -e /root/qauq ]; do sleep 0.2; done; echo typed$((1+1))\n'
expect "typed2"
quit 553 427
again dlogin
asks end

# turning the system off
push 475 470
shows shutdown
is drawn "560 368 60 12" "no window to shut down"
push 679 427
cut=1
