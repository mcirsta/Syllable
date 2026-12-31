#!/bin/sh
# sh tools/benchmark-video.sh BUILD SAMPLES [check|quick|bench|overlay|overlay-quick|av|av-long|hda|hda-long|mix|vhd]
# vhd prepares a separate, disposable Hyper-V disk with both workloads.
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
samples=$(realpath "$2")
mode=${3:-check}
case "$mode" in check|quick|bench|overlay|overlay-quick|av|av-long|hda|hda-long|mix|vhd) ;; *) echo "expected check, quick, bench, overlay, overlay-quick, av[-long], hda[-long], mix or vhd" >&2; exit 2 ;; esac
cmake --build "$build" --target video_checks av_checks disk_image
dir=$(mktemp -d "$build/video.XXXXXX")
echo "Results in $dir"
set -- "$build/playback/pixels" "$build/playback/videoref" "$build/playback/videotest" \
    "$build/playback/libplayback.so.1" "$build/playback/libvideoview.so.1" \
    "$samples/sample.mp4" "$samples/variable.mp4" "$samples/broken.mp4" "$samples/hd.mp4"
if [ "$mode" != check ]; then
    set -- "$@" "$samples/sd.mp4" "$samples/fullhd.mp4" "$samples/uhd.mp4" "$samples/fast.mp4"
fi
talk=talk_video.sh
args=
case "$mode" in
    av*|hda*|mix|vhd)
        set -- "$@" "$build/playback/pcm" "$samples/sample.m4a" "$samples/mono.m4a" "$samples/short-a.mp4" "$samples/short-v.mp4"
        talk=talk_av.sh
        if [ "$mode" = vhd ] && [ -f "$samples/long.mp4" ] || [ "$mode" = av-long ] || [ "$mode" = hda-long ]; then
            set -- "$@" "$samples/long.mp4"
        fi
        ;;
esac
case "$mode" in
    mix|vhd)
        cmake --build "$build" --target mixer_checks
        set -- "$@" "$build/audio/mixcheck"
        ;;
esac
case "$mode" in
    hda*|mix) args="-device intel-hda -device hda-duplex,audiodev=sound -audiodev wav,id=sound,path=$dir/output.wav" ;;
esac
disk=$build/image/syllable.img
afscp=$build/host/afscp
if [ "$mode" = vhd ]; then
    cp --sparse=always "$disk" "$dir/disk.img"
    sh "$tests/text_mode.sh" "$dir/disk.img"
    for file do
        "$afscp" -o 17825792 "$dir/disk.img" put "$file" "/${file##*/}"
    done
    qemu-img convert -f raw -O vpc -o subformat=fixed,force_size=on "$dir/disk.img" "$dir/video.vhd"
    exit
fi
IFS=';'
cmake -DCPUS=2 -DCPU_MODEL="${CPU_MODEL:-}" -DDISK="$disk" -DAFSCP="$afscp" \
    -DPROGRAMS="$*" -DTALK="$talk" -DQEMU_ARGS="$args" -DTALK_ENV="VIDEO_MODE=$mode" \
    -DWORK="$dir/run" -P "$tests/disk_program_test.cmake"
grep -E '^(av |pcm |mono |audio |mix )|passed|overlay |video (before|after|paced|client) ' "$dir/run/run/test.out"
