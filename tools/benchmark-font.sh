#!/bin/sh
# sh tools/benchmark-font.sh BUILD [CLIENT_BUILD]
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
client=$(realpath "${2:-$1}")
cmake --build "$client" --target disk_program_fontbench
work=$(mktemp -d "$build/font.XXXXXX")
echo "Results in $work"
cmake -DCPUS=2 -DDISK="$build/image/syllable.img" -DAFSCP="$build/host/afscp" \
	-DPROGRAM="$client/disk_programs/fontbench" \
	-DTALK=talk_fontbench.sh -DWORK="$work/run" -P "$tests/disk_program_test.cmake"
grep -E '^(fonts|fontmem) ' "$work/run/run/test.out"
