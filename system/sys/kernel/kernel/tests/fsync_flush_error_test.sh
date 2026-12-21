# Runs on our own image, as its start-up script (musl_test.cmake), with two
# FAT disks of which QEMU fails the first flush of the cache
# (fsync_flush_error.blkdebug): the second IDE channel's second disk, and a
# USB stick, a SCSI disk. The first fsync() answers EIO, the next does not.
echo "TEST BEGIN"
mkdir -p /run/f
mount -t fatfs /dev/disk/ata/hdd/raw /run/f
echo "mount: $?"
echo one | dd of=/run/f/a conv=fsync status=none 2>&1
echo "dd 1: $?"
echo two | dd of=/run/f/a conv=fsync status=none 2>&1
echo "dd 2: $?"
umount /run/f
echo "umount: $?"
# the stick, once the USB disk driver has it
n=0
while [ ! -e /dev/disk/scsi/hda/raw ] && [ $n -lt 30 ]
do
	sleep 1
	n=$((n + 1))
done
mount -t fatfs /dev/disk/scsi/hda/raw /run/f
echo "usb mount: $?"
echo one | dd of=/run/f/a conv=fsync status=none 2>&1
echo "usb dd 1: $?"
echo two | dd of=/run/f/a conv=fsync status=none 2>&1
echo "usb dd 2: $?"
umount /run/f
echo "usb umount: $?"
echo "TEST END"
