# For image_talk.sh, install_test: the system that started from the disk
# that starts by itself puts itself on the empty third IDE disk, with the
# test's program from the CD. A file with a typed attribute and an index
# go along, to be found on the new disk (talk_installed.sh).
say 'echo started$((1+1))\n'
expect "started2"
say 'index create /boot level int32 && echo x > /boot/marked && attr /boot/marked level int32 7 && echo marked$((1+1))\n'
expect "marked2"
# a disk device is read and written at any position and length: here
# across the end of its second sector
say 'printf unaligned | dd of=/dev/disk/ata/hdc/raw bs=1 seek=1020 conv=notrunc 2>/dev/null; dd if=/dev/disk/ata/hdc/raw bs=3 skip=340 count=3 2>/dev/null; echo\n'
expect "unaligned"
say 'mkdir /run/cd && mount -t iso9660 /dev/disk/ata/cdb/raw /run/cd && /run/cd/install /dev/disk/ata/hdc/raw /dev/disk/ata/hda/0 /boot /sbin/limine\n'
expect "installed" 180
