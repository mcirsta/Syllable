# For image_talk.sh, users_test: the page Users of the settings
# (../apps/utils/settings/users.cpp). The administrator of the image adds a
# user, whose passwords differ at first, makes them an administrator and
# takes that back. The new user logs in, gets a home and may change their own
# password only, with the old one. Then they are deleted.
#
# The window is in 325,145 to 954,634; the list's lines begin at 208 and are
# 16 high: root, syllable and the new one, anna.

. "${talk%/*}/desktop.sh"

# run COMMAND: in the shell on the serial port
run()
{
	say "$1\\n"
	expect "# " 60
}

# login NAME PASSWORD: with the selected user
login()
{
	keys "$2"
	again registrar
	again Dock
	desktop $1
}

logout()
{
	push 14 14
	shows menu
	is icon "5 201 80 25" "no menu with three categories and the settings"
	push 50 216
	shows quit
	is text "490 360 200 20" "no window to quit"
	push 553 427
	again dlogin
	asks $1
}

# page NAME: opens the settings from the dock's menu, and the page
page()
{
	push 14 14
	shows $1-menu
	is icon "5 201 80 25" "no menu with three categories and the settings"
	push 60 110
	shows $1
	is blank "430 595 50 30" "no window of the settings"
	push 400 609
	is drawn "806 185 78 12" "no page with the users"
}

# fields TEXT...: types each in a field and goes to the next one
fields()
{
	for text
	do
		press "$text"
		key tab
	done
}

enter()
{
	key ret
}

# proves: gives the administrator's password in the window that asks for it
proves()
{
	is drawn "505 385 50 8" "no window that asks for the password"
	is front "600 330 150 10" "the window for the password has not the keys"
	keys "syllable"
}

again dlogin
asks start
login syllable "syllable"
page users
is blank "505 235 45 10" "a third user already"

# a new one
push 625 573
is drawn "472 328 36 12" "no window for a new user"
behind
fields "anna" "Anna B" "secret" "other"
enter
is drawn "472 428 200 12" "nothing says that the passwords differ"
push 700 400
for i in 1 2 3 4 5
do
	key backspace
done
press "secret"
enter
proves
is drawn "505 235 45 10" "no third user"
is blank "806 235 20 10" "the third user is an administrator"
say 'grep anna /etc/passwd\n'
expect "anna:x:1001:1001:Anna B:/home/anna:/bin/bash"

# an administrator, without another question, and none again. The lines stay
# in their order when the head of a column is pressed.
push 540 192
push 700 240
push 698 573
is drawn "508 362 36 10" "no window to edit the user"
push 515 387
enter
is drawn "806 235 20 10" "the third user is no administrator"
say 'grep wheel /etc/group\n'
expect "wheel:x:10:syllable,anna"
push 698 573
is drawn "508 362 36 10" "no second window to edit the user"
push 515 387
enter
is plain "806 235 20 10" "the third user is still an administrator"
say 'grep wheel /etc/group; echo groups$((1+1))\n'
expect "wheel:x:10:syllable"
expect "groups2"

# the new one, who is the first by name, and who has one button only
logout third
is drawn "555 378 46 12" "no three users in the login window"
push 469 350
login anna "secret"
say 'stat -c "%%a %%U:%%G %%n" /home/anna\n'
expect "700 anna:anna /home/anna"
page own
is plain "590 567 65 12" "the new user may add users"
is plain "685 567 30 12" "the new user may edit users"
is plain "855 566 72 12" "the new user may delete users"
push 785 573
is drawn "510 346 45 12" "no window for the password"
behind
fields "wrong" "new1" "new1"
enter
is drawn "472 410 112 12" "nothing says that the old password is wrong"
press "secret"
enter
is blank "510 346 45 12" "the window for the password is still open"
logout changed
login changed "new1"

# deleted; their home stays
logout before
push 577 350
login delete "syllable"
page list
push 700 240
push 892 573
is drawn "581 362 130 10" "no question before a user is deleted"
behind
key alt-w
is blank "581 362 130 10" "the question is still there"
push 892 573
is drawn "581 362 130 10" "no second question before a user is deleted"
push 693 427
proves
is blank "505 235 45 10" "the third user is still there"
say 'grep -c anna /etc/passwd /etc/shadow /etc/group; stat -c "%%a %%u %%n" /home/anna\n'
expect "/etc/passwd:0"
expect "/etc/shadow:0"
expect "/etc/group:0"
expect "700 1001 /home/anna"

# With nothing to do it sleeps.
idle 5 0 Settings
logout last
is blank "555 378 46 12" "still three users in the login window"
