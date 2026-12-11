# For image_talk.sh, stick_boot_test: the system started from a USB stick.
# The root is there, can be written, and the boot partition beside it is
# reached too.
say 'echo started$((1+1)); echo kept > /boot/note && cat /boot/note\n'
expect "started2"
expect "kept"
say 'mkdir /run/b && mount -t fatfs /dev/disk/scsi/hda/0 /run/b && ls /run/b/kernel.so; umount /run/b; sync; echo done$((1+1))\n'
expect "/run/b/kernel.so"
expect "done2"
