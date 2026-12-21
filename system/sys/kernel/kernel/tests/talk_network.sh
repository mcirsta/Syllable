# For image_talk.sh, network_test: the page Network of the settings
# (../apps/utils/settings/network.cpp), with one card, eth0, and QEMU's DHCP
# server, which says the domain example.org. The computer gets another name,
# after one that it cannot have; name servers of the user's own come and go;
# the card gets a fixed address, after one that is none, is turned off, and
# asks the network again, whose answer the list shows by itself.
#
# The window is in 325,145 to 954,634, the page's fields from 608,200, its
# list's first line at 366 and the three buttons below them. The window for a
# card is in 487,280 to 792,499.

. "${talk%/*}/desktop.sh"

# run COMMAND: in the shell on the serial port
run()
{
	say "$1\\n"
	expect "# " 60
}

# until_true COMMAND: runs it there until it succeeds
until_true()
{
	say "until $1; do sleep 0.2; done > /dev/null 2>&1; echo true\$((1+1))\\n"
	expect "true2" 60
}

# empties N: takes the N characters before the cursor from a field
empties()
{
	monitor "sendkey end"
	for i in $(seq $1)
	do
		monitor "sendkey backspace"
		sleep 0.1
	done
}

# dim PLACE WRONG: waits until the place has writing that cannot be changed
dim()
{
	[ -n "$failed" ] && return 1
	sees is_dim "$1" || failed="$2 (dim) in $picture"
}

is_dim()
{
	[ "$(part "$picture" "$1" | grep -c "^[67]. [67]. [67].$")" -gt 10 ] && looks plain "$1"
}

# behind: waits until the window of the settings has given the keys to the one
# in front of it, which is drawn a moment before that
behind()
{
	[ -n "$failed" ] && return 1
	sees all "^[b-f]. [b-f]. [b-f].$" "700 152 100 10" || failed="the settings still have the keys in $picture"
}

apply()
{
	push 769 605
}

# modify: opens the window for the card
modify()
{
	push 897 565
	shows $1
	is drawn "673 467 35 10" "no window for the card"
}

# closed: waits until it has gone
closed()
{
	is plain "673 467 35 10" "the window for the card is still open"
}

again dlogin
asks start
keys "syllable"
again registrar
again Dock
desktop session
until_true "grep -q nameserver /run/resolv.conf"
push 14 14
shows menu
is icon "5 201 80 25" "no menu with the settings"
push 60 110
shows window
is blank "430 595 50 30" "no window of the settings"
push 400 533
is drawn "509 320 110 12" "no page Network"
dim "611 243 90 10" "no domain of the network's"
dim "611 265 70 10" "no name server of the network's"
is drawn "603 361 35 10" "no DHCP"
is drawn "723 361 55 10" "no address of the card's"

# a name that the computer cannot have, and one that it can. The program that
# Apply starts asks for the user's password.
push 700 207
empties 8
press "box 1"
apply
shows password
is text "505 358 250 12" "no window for the password"
keys "syllable"
shows wrong
is drawn "500 370 250 30" "no word of a name that is wrong"
run 'cat /etc/hostname; uname -n'
behind
monitor "sendkey ret"
is plain "500 370 250 30" "the word of a wrong name is still there"
push 700 207
empties 2
press "-1"
apply
until_true 'test $(uname -n) = box-1'
run 'cat /etc/hostname /etc/hosts'
expect "box-1"
expect "127.0.0.1 localhost box-1"

# name servers of the user's own: an address that is none is not taken
push 515 227
is drawn "611 265 70 10" "the name server cannot be changed"
push 700 270
empties 10
press "192.0.2"
apply
shows server
is drawn "500 370 250 30" "no word of a wrong name server"
behind
monitor "sendkey ret"
is plain "500 370 250 30" "the word of a wrong name server is still there"
push 700 270
monitor "sendkey end"
press ".1"
push 700 292
press "10.0.2.3"
apply
until_true 'grep -q 192.0.2.1 /etc/resolv.conf'
run 'cat /etc/resolv.conf'
expect "search example.org"
expect "nameserver 192.0.2.1"
expect "nameserver 10.0.2.3"
push 515 227
shows automatic
is plain "611 287 70 10" "a second name server of the network's"
apply
until_true 'test $(readlink /etc/resolv.conf) = /run/resolv.conf'

# a fixed address: that of the network is none for a card
modify card
push 516 358
push 690 379
press "10.0.2.0"
push 690 401
press "255.255.255.0"
push 690 423
press "10.0.2.2"
monitor "sendkey ret"
is drawn "502 440 200 14" "no word of a wrong address"
push 690 379
empties 1
press "77"
monitor "sendkey ret"
closed
apply
until_true '/boot/desk card eth0 | grep -q "10.0.2.77 255.255.255.0"'
run 'cat /etc/network/interfaces; route -n'
expect "auto eth0"
expect "iface eth0 inet static"
expect "address 10.0.2.77"
expect "netmask 255.255.255.0"
expect "gateway 10.0.2.2"
expect "0.0.0.0         10.0.2.2        0.0.0.0         UG"
expect "10.0.2.0        "
is drawn "603 361 55 10" "the list has not the new settings"

# turned off, and its settings stay for the next time
modify off
push 508 320
monitor "sendkey ret"
closed
apply
is plain "723 361 55 10" "a card that is off has an address"
until_true '/boot/desk card eth0 | grep -q off'
run 'cat /etc/network/interfaces; route -n; echo routes$((1+1))'
expect "iface eth0 inet static"
expect "address 10.0.2.77"
expect "routes2"

# what a new system has: Undo takes it back, and Apply has the card ask the
# network. The answer comes later and is shown without another push.
push 907 605
shows default
is plain "645 361 40 10" "Default did not change the settings"
push 837 605
shows undone
is drawn "645 361 40 10" "Undo did not change the settings back"
push 907 605
shows default2
is plain "645 361 40 10" "Default did not change the settings again"
apply
is drawn "723 361 55 10" "the list has no address of the network's"
dim "611 265 70 10" "no name server of the network's again"
until_true '/boot/desk card eth0 | grep -q "10.0.2.15 "'
until_true 'test $(uname -n) = syllable'
run 'cat /etc/hosts; grep admind /var/log/messages'
expect "127.0.0.1 localhost syllable"
expect "syllable set the name of the computer to box-1"
expect "syllable set the name servers to 192.0.2.1"
expect "syllable set the name servers to those of the network"
expect "syllable changed the network card eth0"

# With nothing to do it sleeps.
idle 5 0 Settings
