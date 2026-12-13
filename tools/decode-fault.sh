#!/bin/sh
# Prints the faults in a kernel log, with kernel addresses given as
# function+offset (and source line, when the kernel was built with -g).
#
#   tools/decode-fault.sh [-b BUILD] LOG
#
# Looks for page faults, panics, failed assertions, UBSan, KASAN, stack
# protector and double fault (kernel stack overflow) reports
# and unimplemented system calls. Addresses inside the kernel image are looked up in BUILD's
# kernel/kernel.so (default ~/build-kernel). An address in a driver that a
# KASAN report names as DRIVER+ADDRESS is looked up in BUILD's
# modules/DRIVER; other addresses in drivers and in programs are printed as
# they are.
build=$HOME/build-kernel
while getopts b: opt
do
	case $opt in
	b) build=$OPTARG ;;
	*) exit 2 ;;
	esac
done
shift $((OPTIND - 1))
[ $# -eq 1 ] || { sed -n '2,5p' "$0"; exit 2; }
kernel=$build/kernel/kernel.so

tr -d '\r' < "$1" | grep -a -n -E \
	'[Pp]anic|Assertion failure|UBSan|KASAN|Stack protector|Kernel stack overflow|Double fault|Illegal instruction|Invalid pagefault|NO AREA FOR ADDRESS|CS::EIP| : [0-9]+ -> [0-9a-f]{8}|Killed by signal|Unimplemented system call|called with invalid' |
while IFS= read -r line
do
	address=$(printf '%s\n' "$line" | sed -n -E 's/.*(CS::EIP = [0-9a-f]{4}::| -> )([0-9a-f]{8})$/\2/p')
	if [ -n "$address" ] && [ "$address" != 00000000 ]
	then
		where=$(addr2line -f -e "$kernel" "0x$address" 2> /dev/null | tr '\n' ' ')
		case $where in
		"?? "*) ;;
		*) line="$line   <$where>" ;;
		esac
	fi
	driver=$(printf '%s\n' "$line" | sed -n -E 's/.* -> [0-9a-f]{8}  ([^ +]+)\+([0-9a-f]+)$/\1 \2/p')
	if [ -n "$driver" ] && [ -f "$build/modules/${driver% *}" ]
	then
		where=$(addr2line -f -e "$build/modules/${driver% *}" "0x${driver#* }" 2> /dev/null | tr '\n' ' ')
		case $where in
		"?? "*) ;;
		*) line="$line   <$where>" ;;
		esac
	fi
	printf '%s\n' "$line"
done
