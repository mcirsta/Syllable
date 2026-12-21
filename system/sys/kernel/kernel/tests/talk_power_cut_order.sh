# For image_talk.sh, power_cut_order_test: blocks are filled with O and freed,
# a file of a FAT disk is written with fsync(), a file is kept open after
# sync(), a file of N is written over them, and QEMU is stopped when the journal
# commits after the write, or 3 s after it, while the cache still writes the
# N (64 blocks each half second). DISK_IMAGE is the disk: the superblock is
# read from it meanwhile.
# lines of 4096 O, then of N
say 's=O; for i in 1 2 3 4 5 6 7 8 9 10 11 12; do s=$s$s; done; i=0; while [ $i -lt 4096 ]; do echo $s; i=$((i + 1)); done > /boot/old && sync && rm /boot/old && sync && echo freed$((1+1))\n'
expect "freed2" 120
# a write past the end of a file: the gap is zeros, not the freed blocks' O
say 'echo x | dd of=/boot/gap bs=1 seek=3000000 conv=notrunc status=none; echo gap=$(tr -d "\\000" < /boot/gap | wc -c)end\n'
expect "gap=2end" 60
# a file of a FAT disk written with fsync()
say 'mkdir -p /run/f && mount -t fatfs /dev/disk/ata/hdb/raw /run/f && s=F && for i in 1 2 3 4 5 6 7 8 9 10; do s=$s$s; done && i=0 && while [ $i -lt 300 ]; do echo $s; i=$((i + 1)); done > /run/f/a && dd if=/run/f/a of=/run/f/c conv=fsync status=none && echo fat$((1+1))\n'
expect "fat2" 60
# a file that stays open through the cut: sync() writes its size
say 'exec 3> /boot/open; echo kept >&3; sync; echo synced$((1+1))\n'
expect "synced2" 60
say 's=N; for i in 1 2 3 4 5 6 7 8 9 10 11 12; do s=$s$s; done; i=0; while [ $i -lt 2048 ]; do echo $s; i=$((i + 1)); done > /boot/new; echo written$((1+1))\n'
expect "written2" 120

# where the journal's entries end, or nothing when it is empty: a commit
# moves the end, letting blocks go that are written home moves the start
end()
{
	set -- $(od -A n -t d8 -j 1120 -N 8 "$DISK_IMAGE") $(od -A n -t d4 -j 1128 -N 4 "$DISK_IMAGE")
	[ "$2" != 0 ] && echo $(($1 + $2))
}
before=$(end)
tries=30
while [ -z "$failed" ] && [ $tries -gt 0 ]
do
	kill -STOP $qemu
	now=$(end)
	[ -n "$now" ] && [ "$now" != "$before" ] && break
	kill -CONT $qemu
	tries=$((tries - 1))
	sleep 0.1
done
kill -9 $qemu
wait $qemu 2> /dev/null
cut=1
