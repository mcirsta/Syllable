# Runs on our own image, as its start-up script (musl_test.cmake), with the
# FAT disk of make_fat_names.sh as the second IDE channel's second disk. Each file must be
# listed, the two whose long names do not fit readdir()'s 255 bytes by their
# short names, and opened and removed by the name it is listed by.
echo "TEST BEGIN"
mkdir -p /run/f
mount -t fatfs /dev/disk/ata/hdd/raw /run/f
echo "mount: $?"
ls /run/f | wc -l
cat /run/f/* | sort | tr '\n' ' '
echo
a=
i=0
while [ $i -lt 100 ]
do
	a="${a}é"
	i=$((i + 1))
done
[ -e "/run/f/$a.txt" ] && echo "A by its long name"
ls /run/f | grep -c '~'
rm /run/f/*
echo "rm: $?"
ls /run/f | wc -l
umount /run/f
mount -t fatfs /dev/disk/ata/hdd/raw /run/f
ls /run/f | wc -l
umount /run/f
echo "TEST END"
