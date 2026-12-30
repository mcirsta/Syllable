#!/bin/sh
# sh tools/benchmark-swap.sh [BUILD [RAM_MiB [CPUS [RUNS]]]]
# Set SWAP_DRAW=1 to run the application server and drawbench concurrently.
# Use a fresh disk for each run. Keep the console and kernel logs.
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "${1:-$HOME/build-kernel}")
ram=${2:-96}
cpus=${3:-2}
runs=${4:-3}
cmake --build "$build" --target disk_program_swapbench
work=$(mktemp -d "$build/swap.XXXXXX")
echo "Results in $work"
disk=$build/image/syllable.img
if [ -n "${SWAP_DRAW:-}" ]; then
	cmake --build "$build" --target disk_program_drawbench
	cp --sparse=always "$disk" "$work/base.img"
	disk=$work/base.img
	"$build/host/afscp" -o 17825792 "$disk" put "$build/disk_programs/drawbench" /drawbench
fi
i=1
while [ "$i" -le "$runs" ]; do
	cmake -DCPUS="$cpus" -DRAM="$ram" -DSWAP=ON -DBENCHMARK=ON -DDISK="$disk" \
		-DAFSCP="$build/host/afscp" -DPROGRAM="$build/disk_programs/swapbench" \
		-DTALK=talk_swapbench.sh -DWORK="$work/$i" -P "$tests/disk_program_test.cmake"
	grep -E '^(start|write|read|recovered|draw) ' "$work/$i/run/test.out"
	grep 'pages out' "$work/$i/run/kernel.log"
	"$build/host/fsck.afs" -o 17825792 "$work/$i/disk.img"
	i=$((i + 1))
done
