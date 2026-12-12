#!/bin/sh
# Makes the disk image that starts by itself: a disk with two partitions and
# the boot loader Limine.
#
#   make-disk.sh OUT ROOT KERNEL MODULES LIMINE LIMINE_SYS
#
# OUT      the disk image to make
# ROOT     an afs volume with the system, as mkfs.afs makes it
# KERNEL   kernel.so
# MODULES  a file that lists the drivers to load with the kernel, as
#          "FILE /system/drivers/PATH" joined with commas (release_modules.txt),
#          with no newline at its end
# LIMINE   Limine's installer, built from system/boot/limine
# LIMINE_SYS  limine-bios.sys of the same Limine (system/boot/limine)
#
# The disk:
#   sector 0      partition table (MBR) and Limine's first stage
#   partition 0   FAT16, 16 MiB, from 1 MiB: Limine, limine.conf, the kernel
#                 and the drivers, each at its path /system/drivers/PATH
#   partition 1   afs, the root: /dev/disk/ata/hda/1 on the first IDE disk
#
# Limine reads FAT and no afs, which is why the kernel and the drivers have
# a partition of their own. Needs mtools, dosfstools and sfdisk.
set -e
out=$1
root=$2
kernel=$3
modules=$4
limine=$5
limine_sys=$6

boot_start=2048		# sectors of 512 bytes
boot_sectors=32768
root_start=$((boot_start + boot_sectors))
root_sectors=$(( ($(stat -c %s "$root") + 511) / 512 ))


# The disk gets an identifier of its own, which the kernel finds its root
# by: the disk need not be the first IDE one then, or an IDE one at all.
disk_id=$(od -An -N4 -tx4 /dev/urandom | tr -d ' ')

work=$out.work
rm -rf "$work" "$out"
mkdir -p "$work/stage"

# what Limine loads: the kernel is told where its root is and to write its
# log as text to the second serial port, and each driver the path it has in
# a running system
{
	printf 'timeout: 0\nserial: yes\n\n/Syllable\n'
	printf '    protocol: multiboot1\n    path: boot():/kernel.so\n'
	printf '    cmdline: rootfs=afs root=PARTUUID=%s-02 debug_port=2 debug_baudrate=115200 debug_plaintext=true\n' $disk_id
	{ tr ',' '\n' < "$modules"; echo; } | while read -r file path
	do
		[ -n "$file" ] || continue
		printf '    module_path: boot():%s\n    module_string: %s\n' "$path" "$path"
	done
} > "$work/stage/limine.conf"
cp "$limine_sys" "$kernel" "$work/stage/"
{ tr ',' '\n' < "$modules"; echo; } | while read -r file path
do
	[ -n "$file" ] || continue
	mkdir -p "$work/stage$(dirname "$path")"
	cp "$file" "$work/stage$path"
done

mkfs.fat -C -F 16 -n SYLBOOT "$work/boot.fat" $((boot_sectors / 2)) > /dev/null
MTOOLS_SKIP_CHECK=1 mcopy -s -i "$work/boot.fat" "$work"/stage/* ::/ < /dev/null

truncate -s $(( (root_start + root_sectors) * 512 )) "$work/disk.img"
printf 'label: dos\nlabel-id: 0x%s\n%d,%d,e,*\n%d,%d,2a\n' $disk_id $boot_start $boot_sectors $root_start $root_sectors | sfdisk -q "$work/disk.img"
dd if="$work/boot.fat" of="$work/disk.img" bs=512 seek=$boot_start conv=notrunc,sparse status=none
dd if="$root" of="$work/disk.img" bs=512 seek=$root_start conv=notrunc,sparse status=none
"$limine" bios-install --quiet "$work/disk.img"

mv "$work/disk.img" "$out"
rm -rf "$work"
