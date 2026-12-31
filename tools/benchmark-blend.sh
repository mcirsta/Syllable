#!/bin/sh
# sh tools/benchmark-blend.sh BUILD [CLIENT_BUILD]
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
client=$(realpath "${2:-$1}")
cmake --build "$client" --target disk_program_blendbench disk_program_scalebench disk_program_drawbench
work=$(mktemp -d "$build/blend.XXXXXX")
echo "Results in $work"
cmake -DCPUS=2 -DDISK="$build/image/syllable.img" -DAFSCP="$build/host/afscp" \
	-DPROGRAM="$client/disk_programs/blendbench" -DPROGRAMS="$client/disk_programs/scalebench;${client}/disk_programs/drawbench" \
	-DTALK=talk_blendbench.sh -DWORK="$work/run" -P "$tests/disk_program_test.cmake"
echo 'Milliseconds per batch, round 0 warms up. See docs/renderer-blending.md for columns.'
grep -E '^(alpha|text|ram|duet|zoom|convert|pair|draw) [0-7] ' "$work/run/run/test.out"
