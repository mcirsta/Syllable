#!/bin/sh
# Manual only. Run QEMU or prepare a fixed disk for a disposable Hyper-V VM.
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
cmake --build "$build" --target disk_image disk_program_remapbench
dir=$(mktemp -d "$build/remap.XXXXXX")
echo "Results in $dir"
disk=$build/image/syllable.img
afscp=$build/host/afscp
prog=$build/disk_programs/remapbench
case "${2:-qemu}" in
    qemu)
        cmake -DCPUS=2 -DDISK="$disk" -DAFSCP="$afscp" -DPROGRAM="$prog" \
            -DTALK=talk_remapbench.sh -DWORK="$dir" -P "$tests/disk_program_test.cmake"
        grep '^remapbench ' "$dir/run/test.out"
        ;;
    vhd)
        cp --sparse=always "$disk" "$dir/disk.img"
        sh "$tests/text_mode.sh" "$dir/disk.img"
        "$afscp" -o 17825792 "$dir/disk.img" put "$prog" /remapbench
        qemu-img convert -f raw -O vpc -o subformat=fixed,force_size=on "$dir/disk.img" "$dir/remap.vhd"
        ;;
    *) echo "Expected qemu or vhd" >&2; exit 2 ;;
esac
