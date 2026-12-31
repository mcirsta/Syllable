#!/bin/sh
# sh tools/benchmark-frames.sh BUILD [CLIENT_BUILD]
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
client=$(realpath "${2:-$1}")
cmake --build "$client" --target disk_program_framebench
work=$(mktemp -d "$build/frames.XXXXXX")
echo "Results in $work"
cmake -DCPUS=2 -DDISK="$build/image/syllable.img" -DAFSCP="$build/host/afscp" \
	-DPROGRAM="$client/disk_programs/framebench" \
	-DTALK=talk_framebench.sh -DWORK="$work/run" -P "$tests/disk_program_test.cmake"
grep -E '^(frames|frame|response) ' "$work/run/run/test.out"
