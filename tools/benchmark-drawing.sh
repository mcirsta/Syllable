#!/bin/sh
# sh tools/benchmark-drawing.sh [BUILD [RUNS]]
# Run on an idle host. Each boot uses a fresh disk and two virtual CPUs.
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "${1:-$HOME/build-kernel}")
runs=${2:-6}
cmake --build "$build" --target disk_program_drawbench disk_program_crowd
work=$(mktemp -d "$build/drawing.XXXXXX")
echo "Results in $work"
stat -c '%s %n' "$build/image/root/usr/bin/appserver" "$build/image/root/usr/lib/libsyllable.so.8"
cp --sparse=always "$build/image/syllable.img" "$work/base.img"
"$build/host/afscp" -o 17825792 "$work/base.img" put "$build/disk_programs/crowd" /crowd
echo 'Milliseconds per batch: fill, small bitmap, large bitmap, move and redraw. Round 0 warms up.'
i=1
while [ "$i" -le "$runs" ]; do
	cmake -DCPUS=2 -DDISK="$work/base.img" -DAFSCP="$build/host/afscp" \
		-DPROGRAM="$build/disk_programs/drawbench" -DTALK=talk_drawbench.sh \
		-DWORK="$work/$i" -P "$tests/disk_program_test.cmake"
	grep -E 'used KiB|draw [0-7] |programs came and went' "$work/$i/run/test.out"
	i=$((i + 1))
done
