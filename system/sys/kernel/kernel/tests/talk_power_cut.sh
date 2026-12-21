# For image_talk.sh, power_cut_test: files are written until the journal
# holds entries that do not start at its first block, and QEMU is stopped
# there. DISK_IMAGE is the disk: the superblock is read from it meanwhile.
# The journal's entries move on when a sync empties it while files are
# written. Each round also writes its number to a new file of /boot/s with
# fsync() and to another with fdatasync() before it says so: after the cut
# those of the last round said are there (power_cut_test.cmake).
say 'echo kept$((20+3)) > /boot/note && sync && echo synced$((1+1))\n'
expect "synced2"
say 'mkdir /boot/work /boot/s && cd /boot/work && i=0; while :; do i=$((i+1)); mkdir d$i; cp /bin/toybox d$i/f; [ $((i%%3)) = 0 ] && rm -r d$((i-1)); [ $((i%%50)) = 5 ] && sync; echo r$i | dd of=/boot/s/f$i conv=fsync status=none; echo r$i | dd of=/boot/s/d$i conv=fdatasync status=none; echo round$i; done\n'
expect "round3" 60

# where the journal's entries start, and how many blocks they are
entries()
{
	od -A n -t d8 -j 1120 -N 8 "$DISK_IMAGE" | tr -d ' '
	od -A n -t d4 -j 1128 -N 4 "$DISK_IMAGE" | tr -d ' '
}
first=$(entries | head -n 1)
tries=600
while [ -z "$failed" ]
do
	# QEMU stands still while the superblock is read, so that what is
	# read is what is cut
	kill -STOP $qemu
	set -- $(entries)
	[ "$1" != "$first" ] && [ "$2" != 0 ] && break
	kill -CONT $qemu
	tries=$((tries - 1))
	if [ $tries -eq 0 ]
	then
		failed="the journal's entries did not move from its first block"
	fi
	sleep 0.2
done
kill -9 $qemu
wait $qemu 2> /dev/null
cut=1
