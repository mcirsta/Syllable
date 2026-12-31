#!/bin/sh
# sh tools/benchmark-damage.sh BUILD [CLIENT_BUILD]
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
client=$(realpath "${2:-$1}")
cmake --build "$client" --target disk_program_damagebench disk_program_layoutbench disk_program_drawbench
work=$(mktemp -d "$build/damage.XXXXXX")
echo "Results in $work"
cmake -DCPUS=2 -DDISK="$build/image/syllable.img" -DAFSCP="$build/host/afscp" \
	-DPROGRAM="$client/disk_programs/damagebench" -DPROGRAMS="$client/disk_programs/layoutbench;${client}/disk_programs/drawbench" \
	-DTALK=talk_damagebench.sh -DWORK="$work/run" -P "$tests/disk_program_test.cmake"
echo 'Milliseconds per batch, round 0 warms up. See docs/renderer-damage.md for columns.'
grep -E '^(damage|overlap|busy|draw|resize50|layout) [0-7] ' "$work/run/run/test.out"
