#!/bin/sh
# sh tools/benchmark-simd.sh BUILD [RUNS [PROGRAM]]
# Supply the same i686 program to both builds for a direct comparison.
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
if [ -n "${3:-}" ]; then
    program=$(realpath "$3")
else
    cmake --build "$build" --target disk_program_simdbench
    program=$build/disk_programs/simdbench
fi
work=$(mktemp -d "$build/simd.XXXXXX")
cp "$program" "$work/simdbench"
echo "Results in $work"
echo 'Batch time in ms for JPEG encode, decode, RGB565 expansion, fill, blend, glyphs and RGB565 packing. Round zero warms up.'
i=1
while [ "$i" -le "${2:-3}" ]; do
    cmake -DCPUS=2 -DDISK="$build/image/syllable.img" -DAFSCP="$build/host/afscp" \
        -DPROGRAM="$work/simdbench" -DTALK=talk_simdbench.sh \
        -DWORK="$work/$i" -P "$tests/disk_program_test.cmake"
    grep '^simd [0-7] ' "$work/$i/run/test.out"
    i=$((i + 1))
done
