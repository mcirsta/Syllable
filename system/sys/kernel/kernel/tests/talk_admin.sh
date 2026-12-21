# For image_talk.sh, admin_test: the admin service (../../../init/admind.c),
# which init starts when a program connects to /run/admin and which ends when
# nobody has asked it for a minute. desk asks it as a user: syllable, who is
# in the group wheel and proves who it is with its password; guest, who is
# not in it; and root, who needs no password. Each connection needs its own
# proof.

d=/boot/desk

say 'echo up$((1+1))\n'
expect "up2"
# a user who is no administrator
say 'echo "guest:x:1001:1001::/tmp:/bin/sh" >> /etc/passwd; echo "guest:x:1001:" >> /etc/group\n'
say 'ls -l /run/admin\n'
expect "srw-rw-rw- 1 root root"
say "$d pid admind || echo none\$((1+1))\\n"
expect "none2"

# a wrong password is answered after a while; without the proof nothing is done
say "$d admin syllable wrong zone Europe/Berlin\\n"
expect "syllable is an administrator"
expect "proof of syllable: Permission denied, after 2 s or more"
expect "zone Europe/Berlin of syllable: Permission denied"
say "$d admin syllable - zone Europe/Berlin\\n"
expect "zone Europe/Berlin of syllable: Permission denied"
say "$d admin guest syllable zone Europe/Berlin\\n"
expect "guest is no administrator"
expect "proof of guest: Operation not permitted"
expect "zone Europe/Berlin of guest: Operation not permitted"
say 'ls /etc/localtime || echo utc$((1+1))\n'
expect "utc2"
# who is no administrator has one connection at a time, which waits for a
# request a few seconds only
say "$d hold guest > /tmp/hold & until grep -q connected /tmp/hold; do sleep 0.2; done; $d hold guest; wait; cat /tmp/hold\n"
expect "hold of guest: closed at once"
expect "hold of guest: closed after 5 s"

# the right one: a time zone, with names that are none, and the time,
# with one that the battery-backed clock cannot keep
say "$d admin syllable syllable zone Europe/Berlin zone ../../etc/shadow zone Nowhere/Land zone Etc time 1956528000 time 3200000000 time -1\\n"
expect "proof of syllable: done, sooner"
expect "zone Europe/Berlin of syllable: done"
expect "zone ../../etc/shadow of syllable: Invalid argument"
expect "zone Nowhere/Land of syllable: Invalid argument"
expect "zone Etc of syllable: Invalid argument"
expect "time 1956528000 of syllable: done"
expect "time 3200000000 of syllable: Invalid argument"
expect "time -1 of syllable: Invalid argument"
say 'readlink /etc/localtime; date +%%Y-%%Z\n'
expect "/usr/share/zoneinfo/Europe/Berlin"
expect "2032-CET"
say 'grep admind /var/log/messages\n'
expect "a wrong password of syllable"
expect "syllable set the time zone to Europe/Berlin"
expect "syllable set the time to 2032-01-01 00:00"

# root, who needs no proof
say "$d admin root - zone UTC\\n"
expect "zone UTC of root: done"
say 'readlink /etc/localtime\n'
expect "/usr/share/zoneinfo/UTC"

# the users: a new one, names and passwords that cannot be used, and the files
say "$d admin syllable syllable add anna 'Anna B' secret user add Bert B b user add 1b B b user add b:b B b user add bert B:b b user add bert B '' user add root B b user add wheel B b user\n"
expect "add anna of syllable: done"
expect "add Bert of syllable: Invalid argument"
expect "add 1b of syllable: Invalid argument"
expect "add b:b of syllable: Invalid argument"
expect "add bert of syllable: Invalid argument"
expect "add bert of syllable: Invalid argument"
expect "add root of syllable: File exists"
expect "add wheel of syllable: File exists"
say 'grep anna /etc/passwd /etc/group; ls -l /etc/passwd /etc/shadow /etc/group; ls /etc | grep new || echo whole$((1+1))\n'
expect "/etc/passwd:anna:x:1002:1002:Anna B:/home/anna:/bin/bash"
expect "/etc/group:anna:x:1002:"
expect "-rw-r--r-- 1 root root"
expect "-rw-r--r-- 1 root root"
expect "-rw------- 1 root root"
expect "whole2"
# who is no administrator changes their own password only, with the old one
say "$d admin anna - change wrong new1 change secret '' change secret new1 change secret new2 password anna new2 add bert B b user delete syllable\n"
expect "change wrong of anna: Permission denied"
expect "change secret of anna: Invalid argument"
expect "change secret of anna: done"
expect "change secret of anna: Permission denied"
expect "password anna of anna: Operation not permitted"
expect "add bert of anna: Operation not permitted"
expect "delete syllable of anna: Operation not permitted"
# an administrator more, and one always stays
say "$d admin syllable syllable edit anna 'Anna C' admin delete syllable; grep wheel /etc/group\n"
expect "edit anna of syllable: done"
expect "delete syllable of syllable: Resource busy"
expect "wheel:x:10:syllable,anna"
say "$d admin anna new1 edit syllable Syllable user edit anna Anna user password anna new3 edit root Root admin edit nobody N user; grep wheel /etc/group\n"
expect "proof of anna: done"
expect "edit syllable of anna: done"
expect "edit anna of anna: Resource busy"
expect "password anna of anna: done"
expect "edit root of anna: Invalid argument"
expect "edit nobody of anna: No such file or directory"
expect "wheel:x:10:anna"
say "$d admin root - delete anna edit syllable Syllable admin delete anna; grep -c anna /etc/passwd /etc/shadow /etc/group; grep wheel /etc/group\n"
expect "delete anna of root: Resource busy"
expect "edit syllable of root: done"
expect "delete anna of root: done"
expect "/etc/passwd:0"
expect "/etc/shadow:0"
expect "/etc/group:0"
expect "wheel:x:10:syllable"
# a home that a deleted user left: its number for the same name, for no other
say "mkdir /home/anna /home/carl; chown 1005:1005 /home/anna; chown 1000:1000 /home/carl; $d admin root - add bert Bert b user add anna Anna a user add carl Carl c user password root b; grep 100 /etc/passwd\n"
expect "add bert of root: done"
expect "add anna of root: done"
expect "add carl of root: File exists"
expect "password root of root: done"
expect "syllable:x:1000:1000:Syllable:/home/syllable:/bin/bash"
expect "bert:x:1006:1006:Bert:/home/bert:/bin/bash"
expect "anna:x:1005:1005:Anna:/home/anna:/bin/bash"
# a group that a change left which was cut off, and a file whose last line has
# no end
say "echo dora:x:1010: >> /etc/group; $d admin root - add dora Dora d user; grep dora /etc/passwd /etc/group; $d admin root - delete dora; grep -c dora /etc/passwd /etc/shadow /etc/group\n"
expect "add dora of root: done"
expect "/etc/passwd:dora:x:1011:1011:Dora:/home/dora:/bin/bash"
expect "/etc/group:dora:x:1011:"
expect "delete dora of root: done"
expect "/etc/passwd:0"
expect "/etc/shadow:0"
expect "/etc/group:0"
say "printf emil:x:1020:1020:E:/home/emil:/bin/bash >> /etc/passwd; $d admin root - edit emil 'E M' user; tail -n 1 /etc/passwd; $d admin root - delete emil; tail -n 1 /etc/passwd\n"
expect "edit emil of root: done"
expect "emil:x:1020:1020:E M:/home/emil:/bin/bash"
expect "delete emil of root: done"
expect "anna:x:1005:1005:Anna:/home/anna:/bin/bash"
say "$d admin syllable syllable delete bert delete anna; grep 'admind: ' /var/log/messages\n"
expect "proof of syllable: done"
expect "delete bert of syllable: done"
expect "syllable added the user anna"
expect "anna changed the password of anna"
expect "syllable changed the administrator anna"
expect "syllable deleted the user anna"

# the network. The name of the computer, with some that it cannot have; it
# finds itself by it, and what else the line had stays.
say "echo '127.0.0.1 localhost syllable tv # mine' > /etc/hosts; echo '192.0.2.9 nas' >> /etc/hosts\n"
say "$d admin syllable syllable host box-1 host -a host 'a b' host a.b host ''; uname -n; cat /etc/hostname /etc/hosts; ls -l /etc/hostname /etc/hosts\n"
expect "host box-1 of syllable: done"
expect "host -a of syllable: Invalid argument"
expect "host a b of syllable: Invalid argument"
expect "host a.b of syllable: Invalid argument"
expect "host  of syllable: Invalid argument"
expect "box-1"
expect "box-1"
expect "127.0.0.1 localhost tv box-1"
expect "192.0.2.9 nas"
expect "-rw-r--r-- 1 root root"
expect "-rw-r--r-- 1 root root"
# the name servers: up to three, with a domain or without, and none again
say "$d admin root - servers '192.0.2.1 192.0.2.2 192.0.2.3' example.org; cat /etc/resolv.conf\n"
expect "servers 192.0.2.1 192.0.2.2 192.0.2.3 of root: done"
expect "search example.org"
expect "nameserver 192.0.2.1"
expect "nameserver 192.0.2.2"
expect "nameserver 192.0.2.3"
say "$d admin root - servers '1.1.1.1 1.1.1.2 1.1.1.3 1.1.1.4' '' servers 1.1.1 '' servers 0.0.0.0 '' servers '' example.org servers 1.1.1.1 'a b' servers 1.1.1.1 a..b; cat /etc/resolv.conf\n"
expect "servers 1.1.1.1 1.1.1.2 1.1.1.3 1.1.1.4 of root: Invalid argument"
expect "servers 1.1.1 of root: Invalid argument"
expect "servers 0.0.0.0 of root: Invalid argument"
expect "servers  of root: Invalid argument"
expect "servers 1.1.1.1 of root: Invalid argument"
expect "servers 1.1.1.1 of root: Invalid argument"
expect "nameserver 192.0.2.3"
say "$d admin root - servers '' ''; readlink /etc/resolv.conf; cat /etc/resolv.conf\n"
expect "servers  of root: done"
expect "/run/resolv.conf"
expect "nameserver 10.0.2.3"
# a network card: settings that it cannot have, and cards that are none
say "$d admin guest guest card eth0 off; $d admin root - card eth9 dhcp card loopback off card eth0 '10.0.2.0 255.255.255.0' card eth0 '10.0.2.255 255.255.255.0' card eth0 '10.0.2.7 255.0.255.0' card eth0 '10.0.2.7 255.255.255.0 10.0.3.2' card eth0 '127.0.0.2 255.0.0.0' card eth0 '10.0.2.7'; $d card eth0\n"
expect "card eth0 of guest: Operation not permitted"
expect "card eth9 of root: No such device"
expect "card loopback of root: Invalid argument"
for i in 1 2 3 4 5 6
do
	expect "card eth0 of root: Invalid argument"
done
expect "eth0 has 10.0.2.15 255.255.255.0"
# a fixed address, then none, then that of the network again, in a file with
# more than this card. The DHCP client ends and starts with that.
say 'f=/etc/network/interfaces; echo "auto lo eth0 # both" > $f; echo "iface lo inet loopback" >> $f; echo "iface eth0 inet dhcp" >> $f\n'
say 'echo "# of the switch" >> $f; echo "hostname x" >> $f; echo "iface eth1 inet static" >> $f; echo "address 10.9.9.9/24" >> $f\n'
say "$d admin syllable syllable card eth0 '10.0.2.77 255.255.255.0 10.0.2.2'; $d pid dhcpc || echo none\$((1+1)); cat \$f; echo end\$((1+1))\n"
expect "card eth0 of syllable: done"
expect "none2"
expect "auto lo"
expect "iface lo inet loopback"
expect "auto eth0"
expect "iface eth0 inet static"
expect "address 10.0.2.77"
expect "netmask 255.255.255.0"
expect "gateway 10.0.2.2"
expect "# of the switch"
expect "hostname x"
expect "iface eth1 inet static"
expect "address 10.9.9.9/24"
expect "end2"
say "$d card eth0; route -n; ls /run/network /run/resolv.conf\n"
expect "eth0 has 10.0.2.77 255.255.255.0"
expect "0.0.0.0         10.0.2.2        0.0.0.0         UG"
expect "10.0.2.0        "
expect "/run/resolv.conf: No such file or directory"
say "$d admin root - card eth0 off; grep eth0 \$f; $d card eth0; route -n | grep eth0 || echo none\$((1+1))\n"
expect "card eth0 of root: done"
expect "iface eth0 inet dhcp"
expect "eth0 is off"
expect "none2"
# one that is not used may have no whole address, and is not used by hand then
say "$d admin root - card eth0 'off 10.0.2.9'; grep -A 3 eth0 \$f; ifup eth0; $d card eth0\n"
expect "card eth0 of root: done"
expect "iface eth0 inet static"
expect "address 10.0.2.9"
expect "hostname x"
expect "eth0: the address in /etc/network/interfaces cannot be used"
expect "eth0 is off"
say "$d admin root - card eth0 dhcp; until $d card eth0 | grep 10.0.2.15; do sleep 0.2; done; grep eth0 \$f; $d pid dhcpc && echo runs\$((1+1))\n"
expect "card eth0 of root: done"
expect "eth0 has 10.0.2.15"
expect "auto eth0"
expect "iface eth0 inet dhcp"
expect "runs2"
# once more while it is asked for: there is one client only
say "$d admin root - card eth0 dhcp card eth0 dhcp; until grep bound /run/network/eth0; do sleep 0.2; done; $d card eth0; route -n | grep UG | wc -l\n"
expect "card eth0 of root: done"
expect "card eth0 of root: done"
expect "bound"
expect "eth0 has 10.0.2.15"
expect "1"
# by hand, as root
say "ifdown eth0; $d card eth0; ifup eth0; ifup eth9; echo \$?; ifup; echo \$?; until $d card eth0 | grep 10.0.2.15; do sleep 0.2; done\n"
expect "eth0 is off"
expect "eth9: the card: No such device"
expect "1"
expect "usage: ifup"
expect "2"
expect "eth0 has 10.0.2.15"

# with nobody asking it ends, and the next one starts it again; also when
# the last one went while its wrong password waited for the answer
say "$d admin syllable wrong &\n"
expect "syllable is an administrator"
say 'kill $!; wait\n'
say "while $d pid admind > /dev/null; do sleep 1; done; echo ended\$((1+1))\\n"
expect "ended2" 120
say "$d admin root - zone Europe/Paris\\n"
expect "zone Europe/Paris of root: done"
say 'readlink /etc/localtime\n'
expect "/usr/share/zoneinfo/Europe/Paris"
