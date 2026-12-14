#!/bin/sh
# Runs a command (QEMU) until PATTERN shows in FILE, or for SECONDS at most,
# and then stops it. With an empty PATTERN it runs for SECONDS. A PATTERN
# "@LIST" names a file of lines: the command runs until FILE has the text of
# every one of them, in any order.
#
#   run_qemu.sh FILE PATTERN SECONDS LOG command...
#
# The kernel log goes to LOG: the command gets one more serial port, after
# those it names, on a pair of pipes beside LOG. When PATTERN did not show in
# time, the kernel debugger is asked through that port what every thread
# waits for, who owns each semaphore and, in a Debug kernel, the call stack
# of each thread that waits; the answers end up in LOG.
# SYLLABLE_TEST_TIME_SCALE in the environment multiplies SECONDS (Debug).
file=$1
pattern=$2
seconds=$(( $3 * ${SYLLABLE_TEST_TIME_SCALE:-1} ))
log=$4
shift 4

pipe=$log.dbg
rm -f "$pipe.in" "$pipe.out"
mkfifo "$pipe.in" "$pipe.out" || exit 1

"$@" -chardev "pipe,id=klog,path=$pipe,logfile=$log" -serial chardev:klog &
pid=$!
cat "$pipe.out" > /dev/null &
reader=$!
exec 3> "$pipe.in"

# is what is waited for in FILE?
seen()
{
	case $pattern in
	@*)
		while IFS= read -r line
		do
			grep -a -q -F -- "$line" "$file" 2> /dev/null || return 1
		done < "${pattern#@}"
		return 0
		;;
	*)
		grep -a -q -- "$pattern" "$file" 2> /dev/null
		;;
	esac
}

found=0
[ -z "$pattern" ] && found=1
while [ "$seconds" -gt 0 ] && kill -0 $pid 2> /dev/null
do
	if [ -n "$pattern" ] && seen
	then
		found=1
		# let the lines that follow at once arrive too
		sleep 2
		break
	fi
	sleep 1
	seconds=$((seconds - 1))
done
if [ $found -eq 0 ] && kill -0 $pid 2> /dev/null
then
	# the first, empty line is for what may be left in the debugger's buffer;
	# trace_threads, the stacks of the waiting threads, is in Debug kernels only
	for command in "" ps ls_sem trace_threads
	do
		printf '%s\r' "$command" >&3
		sleep 3
	done
fi
exec 3>&-
kill $pid 2> /dev/null
wait $pid 2> /dev/null
kill $reader 2> /dev/null
rm -f "$pipe.in" "$pipe.out"
exit 0
