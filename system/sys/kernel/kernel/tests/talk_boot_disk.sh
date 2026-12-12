# For image_talk.sh, boot_disk_test: the system that Limine started from the
# disk. Its root is the second partition and can be written; the first,
# which the kernel and the drivers came from, is reached as well.
# Until the shell started, the screen showed the kernel's log, and the
# shell's prompt came below it: the screen is full of text.
say 'echo up$((1+1))\n'
expect "up2"
if [ -z "$failed" ] && [ "$(lit "$work/log.ppm")" -lt 100000 ]
then
	failed="the screen does not show the kernel's log"
fi
say 'echo started$((1+1)); echo kept > /boot/note && cat /boot/note\n'
expect "started2"
expect "kept"
# the network card's driver and its interface came from the disk, and init
# started the DHCP client on it
say 'n=0; while ! grep -q nameserver /etc/resolv.conf 2> /dev/null && [ $n -lt 30 ]; do sleep 1; n=$((n+1)); done; cat /etc/resolv.conf\n'
expect "nameserver 10.0.2.3"
# and logged to the system log, which is on the disk
say 'grep -q "dhcpc.*nameserver 10.0.2.3" /var/log/messages && echo logged$((1+1))\n'
expect "logged2"
say 'grep -q "Kernel: .*Init virtual file system" /var/log/messages && echo klogged$((1+1))\n'
expect "klogged2"
say 'mkdir /run/b && mount -t fatfs /dev/disk/ata/hda/0 /run/b && ls /run/b/kernel.so /run/b/limine.conf /run/b/system/drivers/fs/afs; umount /run/b; sync; echo done$((1+1))\n'
expect "/run/b/kernel.so"
expect "/run/b/limine.conf"
expect "/run/b/system/drivers/fs/afs"
expect "done2"
# Limine left the screen in a graphics mode, and the console driver has a
# terminal there: it knows its size in characters, a shell runs on it, and
# what is typed on the keyboard reaches that shell.
say 'set -- $(stty size < /dev/tty1); [ $1 -ge 25 ] && [ $2 -ge 80 ] && echo size$((1+1))\n'
expect "size2"
keys 'echo k>/boot/typed'
say 'while [ ! -f /boot/typed ]; do sleep 1; done; echo typed$((1+1))\n'
expect "typed2"
# A key that is held repeats: x, down for a second and a half, comes many
# times, about 30. Under load the guest wakes up less often and the console
# does not make up for repeats it missed, as Linux does not: the test wants
# at least 3, which a key that did not repeat cannot give.
press 'echo '
monitor "sendkey x 1500"
sleep 2
keys '>/boot/held'
say 'while [ ! -f /boot/held ]; do sleep 1; done; read held < /boot/held; if [ ${#held} -ge 3 ] && [ ${#held} -le 60 ]; then echo repeated$((1+1)); else echo "held ${#held}: $held"; fi\n'
expect "repeated2"
# The terminal carries out escape sequences and answers a question: after
# clearing the screen, going to line 5, column 10 and writing two
# characters, it reports the cursor in column 12 of line 5.
say "echo 'printf \"\\\\033[2J\\\\033[5;10Hab\\\\033[6n\"; read -s -d R x; echo \"at\${x#??}\" > /boot/cpr' > /boot/cpr.sh\\n"
keys 'sh /boot/cpr.sh'
say 'while [ ! -f /boot/cpr ]; do sleep 1; done; cat /boot/cpr\n'
expect "at5;12"
# and something is drawn: a picture of the screen is not all black
if [ -z "$failed" ] && [ "$(lit "$work/screen.ppm")" -lt 1000 ]
then
	failed="nothing is drawn on the screen"
fi
