#!/bin/sh
# Runs a shell script inside Syllable in QEMU and prints what it wrote.
#
#   tools/guest-run.sh [-b BUILD] [-t SECONDS] [-g] SCRIPT [FILE...] [-- QEMU-ARGS...]
#
# Boots our own image from a CD, with the kernel, the drivers and the files of
# the image (image/root) built in BUILD (default ~/build-kernel). SCRIPT and
# the FILEs are in /test of that CD; the guest's bash runs SCRIPT. QEMU is
# stopped when the script ends, or after SECONDS (default 120).
# Disks given in QEMU-ARGS are written as usual. The guest has
# SYLLABLE_TEST_CPUS processors, 2 if it is not set, as the tests have.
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

[ -x "$build/image/root/sbin/init" ] || { echo "$build has no image of our own: see kernel/CMakeLists.txt" >&2; exit 1; }
modules=$(cat "$build/release_modules.txt")

work=$(mktemp -d "${TMPDIR:-/tmp}/guest-run.XXXXXX")
cp -a "$build/image/root" "$work/cd"
mkdir "$work/cd/test"
cp "$1" "$work/cd/test/script.sh"
shift
while [ $# -gt 0 ] && [ "$1" != "--" ]
do
	cp "$1" "$work/cd/test/"
	shift
done
[ "$1" = "--" ] && shift
cat > "$work/cd/etc/rc" <<'END'
exec > /dev/misc/com/1 2>&1
echo "TEST BEGIN"
bash /test/script.sh
echo "TEST END"
END
xorriso -as mkisofs -quiet -R -uid 0 -gid 0 -o "$work/test.iso" "$work/cd" 2> /dev/null
rm -r "$work/cd"

sh "$tools/../system/sys/kernel/kernel/tests/run_qemu.sh" "$work/test.out" "TEST END" "$seconds" "$work/kernel.log" \
	qemu-system-i386 -smp "${SYLLABLE_TEST_CPUS:-2}" -kernel "$build/kernel/kernel.so" -initrd "$modules" \
	-append "rootfs=iso9660 root=@boot disable_config=true debug_port=2 debug_baudrate=115200 debug_plaintext=true" \
	-cdrom "$work/test.iso" \
	-display none -vga std -serial "file:$work/test.out" \
	-no-reboot -m 512 $gdb "$@"

tr -d '\r' < "$work/test.out"
sh "$tools/decode-fault.sh" -b "$build" "$work/kernel.log"
echo "guest output and kernel log: $work" >&2
