#!/bin/sh
# Runs a command (QEMU) until PATTERN shows in FILE, or for SECONDS at most,
# and then stops it. With an empty PATTERN it runs for SECONDS.
#
#   run_qemu.sh FILE PATTERN SECONDS LOG command...
#
# The kernel log goes to LOG: the command gets one more serial port, after
# those it names, on a pair of pipes beside LOG. When PATTERN did not show in
# time, the kernel debugger is asked through that port what every thread
# waits for and who owns each semaphore; the answers end up in LOG.
file=$1
pattern=$2
seconds=$3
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

found=0
[ -z "$pattern" ] && found=1
while [ "$seconds" -gt 0 ] && kill -0 $pid 2> /dev/null
do
	if [ -n "$pattern" ] && grep -a -q -- "$pattern" "$file" 2> /dev/null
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
	# the first, empty line is for what may be left in the debugger's buffer
	for command in "" ps ls_sem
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
