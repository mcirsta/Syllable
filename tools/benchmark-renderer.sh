#!/bin/sh
# sh tools/benchmark-renderer.sh [BUILD]
# The same program without an argument is the renderer_test pixel check.
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "${1:-$HOME/build-kernel}")
cmake --build "$build" --target disk_program_renderer
work=$(mktemp -d "$build/renderer.XXXXXX")
echo "Results in $work"
echo 'Milliseconds per 32 rectangles: fill, copy, misaligned copy, shift right, shift down. Round 0 warms up.'
cmake -DCPUS=2 -DDISK="$build/image/syllable.img" -DAFSCP="$build/host/afscp" \
	-DPROGRAM="$build/disk_programs/renderer" -DTALK=talk_renderer.sh -DTALK_ENV=BENCHMARK=1 \
	-DWORK="$work/test" -P "$tests/disk_program_test.cmake"
grep -E 'renderer CPU |^pixels ' "$work/test/run/test.out"
