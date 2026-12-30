#!/bin/sh
# sh tools/benchmark-framebuffer.sh [BUILD [RUNS]]
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "${1:-$HOME/build-kernel}")
runs=${2:-3}
cmake --build "$build" --target disk_program_fbbench
work=$(mktemp -d "$build/framebuffer.XXXXXX")
echo "Results in $work"
echo 'Milliseconds for map, 16 fills, 16 copies, unmap. Round 0 warms up.'
i=1
while [ "$i" -le "$runs" ]; do
	cmake -DCPUS=2 -DDISK="$build/image/syllable.img" -DAFSCP="$build/host/afscp" \
		-DPROGRAM="$build/disk_programs/fbbench" -DTALK=talk_fbbench.sh \
		-DWORK="$work/$i" -P "$tests/disk_program_test.cmake"
	grep -E 'fb |fbtime ' "$work/$i/run/test.out"
	i=$((i + 1))
done
