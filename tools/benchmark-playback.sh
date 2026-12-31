#!/bin/sh
# sh tools/benchmark-playback.sh BUILD SAMPLES [check|bench|vhd]
# vhd prepares a separate, disposable Hyper-V disk with both workloads.
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
samples=$(realpath "$2")
mode=${3:-check}
case "$mode" in check|bench|vhd) ;; *) echo "expected check, bench or vhd" >&2; exit 2 ;; esac
cmake --build "$build" --target playback_checks
dir=$(mktemp -d "$build/playback.XXXXXX")
echo "Results in $dir"
set -- "$build/playback/playcheck" "$build/playback/playfast" "$build/playback/libplayback.so.1" \
    "$samples/sample.mp4" "$samples/sample.mkv" "$samples/sample.m4a" "$samples/broken.mp4"
if [ "$mode" != check ]; then
    set -- "$@" "$samples/hd.mp4" "$samples/fullhd.mp4"
fi
disk=$build/image/syllable.img
afscp=$build/host/afscp
if [ "$mode" = vhd ]; then
    cp --sparse=always "$disk" "$dir/disk.img"
    sh "$tests/text_mode.sh" "$dir/disk.img"
    for file do
        "$afscp" -o 17825792 "$dir/disk.img" put "$file" "/${file##*/}"
    done
    qemu-img convert -f raw -O vpc -o subformat=fixed,force_size=on "$dir/disk.img" "$dir/playback.vhd"
    exit
fi
IFS=';'
cmake -DCPUS=2 -DCPU_MODEL="${CPU_MODEL:-}" -DDISK="$disk" -DAFSCP="$afscp" \
    -DPROGRAMS="$*" -DTALK=talk_playback.sh -DTALK_ENV="PLAYBACK_MODE=$mode" \
    -DWORK="$dir/run" -P "$tests/disk_program_test.cmake"
grep -E 'client=|playback (shared|native|passed)|decoded /boot|^decode ' "$dir/run/run/test.out"
