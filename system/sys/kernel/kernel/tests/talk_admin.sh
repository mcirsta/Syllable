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

# with nobody asking it ends, and the next one starts it again; also when
# the last one went while its wrong password waited for the answer
say "$d admin syllable wrong & sleep 1; kill \$!; wait\n"
expect "syllable is an administrator"
say "while $d pid admind > /dev/null; do sleep 1; done; echo ended\$((1+1))\\n"
expect "ended2" 120
say "$d admin root - zone Europe/Paris\\n"
expect "zone Europe/Paris of root: done"
say 'readlink /etc/localtime\n'
expect "/usr/share/zoneinfo/Europe/Paris"
