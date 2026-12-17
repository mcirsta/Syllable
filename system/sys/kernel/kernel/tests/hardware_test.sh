# Runs on our own image, as its start-up script (musl_test.cmake), with the
# network, USB and sound hardware that QEMU has and we have drivers for
# (kernel/CMakeLists.txt). Each card fetches a page whose text is the card's
# name: every card has a web server of its own (internet_http.sh). The
# kernel log must have the lines of hardware_test.kernel.
echo "TEST BEGIN"
for i in 0 1 2 3 4
do
	ifconfig eth$i 10.0.2.15 netmask 255.255.255.0 up
	wget -O - http://10.0.2.100/hello.txt
	ifconfig eth$i down
done | sort

# the stick, once the USB disk driver has it: the end of its first sector
n=0
while [ ! -e /dev/disk/scsi/hda/raw ] && [ $n -lt 30 ]
do
	sleep 1
	n=$((n + 1))
done
echo "stick:" $(dd if=/dev/disk/scsi/hda/raw bs=512 count=1 2> /dev/null | od -An -tx1 -j510)

# What the drivers have found, read in one piece and in small ones
echo "devices:" $(cut -f1 /dev/devices | sort -u)
echo "network:" $(grep -c "^net" /dev/devices)
dd if=/dev/devices bs=7 2> /dev/null | cmp - /dev/devices
echo "in pieces: $?"

# The es1370 plays what it gets. The HD audio driver takes no sound before a
# program has chosen its format, and says so at once.
head -c 8192 /dev/zero > /dev/audio/es1370
echo "es1370: $?"
head -c 8192 /dev/zero > /dev/audio/hda_*
echo "hda without a format: $?"
echo "TEST END"
