# For image_talk.sh, boot_disk_test: the system that Limine started from the
# disk. Its root is the second partition and can be written; the first,
# which the kernel and the drivers came from, is reached as well.
say 'echo started$((1+1)); echo kept > /boot/note && cat /boot/note\n'
expect "started2"
expect "kept"
say 'mkdir /run/b && mount -t fatfs /dev/disk/ata/hda/0 /run/b && ls /run/b/kernel.so /run/b/limine.conf /run/b/system/drivers/fs/afs; umount /run/b; sync; echo done$((1+1))\n'
expect "/run/b/kernel.so"
expect "/run/b/limine.conf"
expect "/run/b/system/drivers/fs/afs"
expect "done2"
