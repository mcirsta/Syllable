# For image_talk.sh, power_cut_order_test: the system starts from the disk
# that talk_power_cut_order.sh left: the file holds lines of N, or less of them: no line without N,
# the file kept open holds what was written before sync(), and the FAT
# file written with fsync() is whole.
say 'mkdir -p /run/f; mount -t fatfs /dev/disk/ata/hdb/raw /run/f; echo fat=$(grep -c FFFF /run/f/c); echo open=$(cat /boot/open); echo foreign $(grep -c -v N /boot/new) size $(wc -c < /boot/new) end$((1+1))\n'
expect "end2" 60
