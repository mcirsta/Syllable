# Runs on our own image, as its start-up script (musl_test.cmake), with a
# FAT disk of which QEMU fails every write as the second IDE channel's
# second disk (fsync_error.blkdebug).
echo "TEST BEGIN"
mkdir -p /run/f
mount -t fatfs /dev/disk/ata/hdd/raw /run/f
echo "mount: $?"
/test/fsync_error
echo "exit status $?"
umount /run/f
echo "umount: $?"
echo "TEST END"
