#!/bin/sh
# Runs a shell script inside Syllable in QEMU and prints what it wrote.
#
#   tools/guest-run.sh [-b BUILD] [-t SECONDS] [-g] SCRIPT [FILE...] [-- QEMU-ARGS...]
#
# Boots the disk image of the build tree (SYLLABLE_DISK, which needs the test
# hook of docs/milestone-1.md) with the kernel and drivers built in BUILD
# (default ~/build-kernel). SCRIPT and the FILEs are put on a CD that the
# guest mounts on /test; SCRIPT is run by the guest's sh. QEMU is stopped when
# the script ends, or after SECONDS (default 120).
# The disk image is not changed: its writes are thrown away. Disks given
# in QEMU-ARGS are written as usual. The guest has SYLLABLE_TEST_CPUS
# processors, 2 if it is not set, as the tests have.
#
#   -g   wait for gdb before starting (QEMU -s -S; in gdb: target remote :1234)
#
# The guest output and the kernel log are kept in the directory named at the
# end. Faults in the kernel log are printed, decoded by decode-fault.sh.
set -e
tools=$(dirname "$(readlink -f "$0")")
build=$HOME/build-kernel
seconds=120
gdb=""
while getopts b:t:g opt
do
	case $opt in
	b) build=$OPTARG ;;
	t) seconds=$OPTARG ;;
	g) gdb="-s -S" ;;
	*) exit 2 ;;
	esac
done
shift $((OPTIND - 1))
[ $# -ge 1 ] || { sed -n '2,5p' "$0"; exit 2; }

disk=$(sed -n 's/^SYLLABLE_DISK:FILEPATH=//p' "$build/CMakeCache.txt")
[ -n "$disk" ] || { echo "SYLLABLE_DISK is not set in $build" >&2; exit 1; }
modules=$(cat "$build/release_modules.txt")

work=$(mktemp -d "${TMPDIR:-/tmp}/guest-run.XXXXXX")
mkdir "$work/cd"
cp "$1" "$work/cd/script.sh"
shift
while [ $# -gt 0 ] && [ "$1" != "--" ]
do
	cp "$1" "$work/cd/"
	shift
done
[ "$1" = "--" ] && shift
cat > "$work/cd/test.sh" <<'END'
echo "TEST BEGIN"
sh /test/script.sh
echo "TEST END"
END
xorriso -as mkisofs -quiet -R -o "$work/test.iso" "$work/cd" 2> /dev/null

sh "$tools/../system/sys/kernel/kernel/tests/run_qemu.sh" "$work/test.out" "TEST END" "$seconds" "$work/kernel.log" \
	qemu-system-i386 -smp "${SYLLABLE_TEST_CPUS:-2}" -kernel "$build/kernel/kernel.so" -initrd "$modules" \
	-append "root=/dev/disk/ata/hda/0 debug_port=2 debug_baudrate=115200 debug_plaintext=true" \
	-drive "file=$disk,format=raw,if=ide,index=0,snapshot=on" \
	-drive "file=$work/test.iso,media=cdrom,if=ide,index=1" \
	-display none -vga std -serial "file:$work/test.out" \
	-no-reboot -m 512 $gdb "$@"

tr -d '\r' < "$work/test.out"
sh "$tools/decode-fault.sh" -b "$build" "$work/kernel.log"
echo "guest output and kernel log: $work" >&2
