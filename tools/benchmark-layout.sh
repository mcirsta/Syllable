#!/bin/sh
# sh tools/benchmark-layout.sh BUILD [CLIENT_BUILD]
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
client=$(realpath "${2:-$1}")
cmake --build "$client" --target disk_program_layoutbench disk_program_drawbench
work=$(mktemp -d "$build/layout.XXXXXX")
echo "Results in $work"
cmake -DCPUS=2 -DDISK="$build/image/syllable.img" -DAFSCP="$build/host/afscp" \
	-DPROGRAM="$client/disk_programs/layoutbench" -DPROGRAMS="$client/disk_programs/drawbench" \
	-DTALK=talk_layoutbench.sh -DWORK="$work/run" -P "$tests/disk_program_test.cmake"
echo 'Milliseconds per batch, round 0 warms up. Layout: siblings, nested, damage, visibility, mixed.'
grep -E '^(resize(10|50|200)|layout|draw) [0-7] ' "$work/run/run/test.out"
