# For image_talk.sh: the shell, the tools and the terminal of our own image.
say 'echo hello $((6*7))\n'
expect "hello 42"

say '[ -t 0 ] && echo "$PATH $HOME $0"\n'
expect "/sbin:/bin:/usr/bin /root -bash"

# the places that init links into the boot file system
say 'cd /lib && echo ld-musl*\n'
expect "ld-musl-i386.so.1"
say 'cd /sbin && echo in*\n'
expect "init"
say 'cd /etc && read line < motd && echo $line; cd /\n'
expect "Syllable"

# a program linked with libc.so, and a pipe between two programs
say 'hello one two | hello three four\n'
expect "argv=hello three four"
say 'hello a b; echo status$?\n'
expect "argv=hello a b"
expect "status7"

# the tools: toybox, by the links to it
say 'ls /bin/toybox /sbin; cat /etc/motd\n'
expect "/bin/toybox"
expect "init"
expect "Syllable"
say 'cd /tmp && mkdir -p a/b && echo text > a/b/f && cp a/b/f g && mv g h && ls -l h | wc -l && cat h && rm -r a h && ls | wc -l; cd /\n'
expect "1"
expect "text"
expect "0"
say 'echo one two | sed s/one/three/ | tr a-z A-Z | grep -c THREE; uname -s\n'
expect "1"
expect "Syllable"

# the terminal as stty sees it
say 'stty -a\n'
expect "ospeed 115200 baud; rows 25; columns 80"
expect "erase = ^?"
expect "isig icanon iexten echo"

# links, modes and times, which toybox sets by calls relative to a directory
say 'cd /tmp && echo x > f && ln -s f l && readlink l && chmod 640 f && stat -c "mode %%a" f && touch -d @1000000 f && stat -c "time %%Y" f; cd /\n'
expect "f"
expect "mode 640"
expect "time 1000000"
say 'cd /tmp && mkdir d && mv f d/ && [ -e d/f ] && [ ! -e f ] && rm l d/f && rmdir d && ls | wc -l; cd /\n'
expect "0"

# files in memory
say 'echo kept$((1+1)) > /tmp/file && read line < /tmp/file && echo $line\n'
expect "kept2"

# so are the homes of the users on the CD, where the rest cannot be written;
# only root may read the passwords
say 'touch /home/file && rm /home/file && stat -c "mode %%a %%U" /home /tmp /run /etc/shadow /root/\n'
expect "mode 755 root"
expect "mode 1777 root"
expect "mode 755 root"
expect "mode 600 root"
expect "mode 700 root"

# the port is a terminal
say '[ -t 0 ] && [ -t 1 ] && [ -t 2 ] && echo term$((1+1))\n'
expect "term2"

# the erase key
say 'echo abX\177c$((1+1))\n'
expect "abc2"

# the terminal by its other name
say 'echo devtty$((3+3)) > /dev/tty\n'
expect "devtty6"

# the interrupt key ends a loop
say 'while :; do :; done\n'
sleep 1
say '\003'
say 'echo after $?\n'
expect "after 130"

# the suspend key stops a program, and the shell has it as a job
say 'sleep 30\n'
sleep 1
say '\032'
expect "Stopped"
say 'kill %%1; wait; echo jobs$((1+1))\n'
expect "jobs2"

# a job in the background
say 'sleep 1 & wait; echo background$((2+2))\n'
expect "background4"

# line editing: to the start of the line, and the line before this one
# again
say 'cho edit$((2+2))\001e\n'
expect "edit4"
say '\020\n'
expect "edit4"
# init started the DHCP client on the network card: the name server it
# writes last comes from QEMU's DHCP server
say 'n=0; while ! grep -q nameserver /etc/resolv.conf 2> /dev/null && [ $n -lt 30 ]; do sleep 1; n=$((n+1)); done; cat /etc/resolv.conf; route -n | grep "^0.0.0.0"\n'
expect "nameserver 10.0.2.3"
expect "10.0.2.2"

# the system log: dhcpc logs to it, and so does logger; /var/log cannot be
# written on the CD, so it is in /run/log
say 'logger -t mine hello$((2+3)); sleep 1; grep -q "dhcpc.*nameserver 10.0.2.3" /run/log/messages && echo dhcpc$((1+1)); grep mine /run/log/messages\n'
expect "dhcpc2"
expect "mine: hello5"

# the kernel's log: klogd has passed it to the system log from the start of
# the boot, and dmesg reads it (-S: there is no /dev/kmsg), then clears it
say 'grep -q "Kernel: \[ *[0-9.]*\] .*Init virtual file system" /run/log/messages && echo klog$((1+1))\n'
expect "klog2"
say 'a=$(dmesg -S | grep -c "Init virtual file system"); dmesg -S -c > /dev/null; b=$(dmesg -S | grep -c "Init virtual file system"); echo dmesg$a$b$((1+1))\n'
expect "dmesg102"

# end of file ends the shell, and init starts another
say 'echo $$ > /tmp/first\n'
expect "# "
say '\004'
expect "logout"
expect "# " 30
say 'read first < /tmp/first; [ $first != $$ ] && echo again$((2+2))\n'
expect "again4"
