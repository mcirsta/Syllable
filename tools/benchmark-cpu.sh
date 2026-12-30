#!/bin/sh
# sh tools/benchmark-cpu.sh BUILD [RUNS]
# Use the same build of cpubench for both disks when comparing kernels.
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
cmake --build "$build" --target disk_program_cpubench
work=$(mktemp -d "$build/cpu.XXXXXX")
echo "Results in $work"
echo 'Milliseconds per batch: integer, x87, SSE2, semaphore, mutex, fork. Round 0 warms up.'
i=1
while [ "$i" -le "${2:-4}" ]; do
	cmake -DCPUS=2 -DDISK="$build/image/syllable.img" -DAFSCP="$build/host/afscp" \
		-DPROGRAM="$build/disk_programs/cpubench" -DTALK=talk_cpubench.sh \
		-DWORK="$work/$i" -P "$tests/disk_program_test.cmake"
	grep '^cpu [0-7] ' "$work/$i/run/test.out"
	i=$((i + 1))
done
