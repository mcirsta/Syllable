#!/bin/sh
# sh tools/benchmark-video.sh BUILD SAMPLES [check|quick|bench|overlay|overlay-quick|av|av-long|hda|hda-long|mix|vhd|player|player-vhd|formats|formats-vhd]
# vhd prepares a separate, disposable Hyper-V disk with both workloads.
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
samples=$(realpath "$2")
mode=${3:-check}
case "$mode" in check|quick|bench|overlay|overlay-quick|av|av-long|hda|hda-long|mix|vhd|player|player-vhd|formats|formats-vhd) ;; *) echo "expected check, quick, bench, overlay, overlay-quick, av[-long], hda[-long], mix, vhd, player[-vhd] or formats[-vhd]" >&2; exit 2 ;; esac
set -- video_checks av_checks disk_image
case "$mode" in
    player|player-vhd|formats|formats-vhd) set -- "$@" player_checks ;;
    mix|vhd) set -- "$@" mixer_checks ;;
esac
case "$mode" in formats*) set -- "$@" format_checks ;; esac
cmake --build "$build" --target "$@"
dir=$(mktemp -d "$build/video.XXXXXX")
echo "Results in $dir"
set -- "$build/playback/pixels" "$build/playback/videoref" "$build/playback/videotest" \
    "$samples/sample.mp4" "$samples/variable.mp4" "$samples/broken.mp4" "$samples/hd.mp4"
case "$mode" in
    player|player-vhd|formats|formats-vhd)
        set -- "$@" "$build/playback/playercheck" "$samples/multi.mkv" "$samples/sample.mkv"
        ;;
    *)
        set -- "$@" "$build/playback/libplayback.so.1" "$build/playback/libvideoview.so.1"
        ;;
esac
case "$mode" in
    formats*) set -- "$@" "$build/playback/formats" "$build/playback/formatfast" "$samples"/g-* ;;
esac
if [ "$mode" != check ]; then
    set -- "$@" "$samples/sd.mp4" "$samples/fullhd.mp4" "$samples/uhd.mp4" "$samples/fast.mp4"
fi
talk=talk_video.sh
args=
case "$mode" in
    av*|hda*|mix|vhd|player|player-vhd|formats|formats-vhd)
        set -- "$@" "$build/playback/pcm" "$samples/sample.m4a" "$samples/mono.m4a" "$samples/short-a.mp4" "$samples/short-v.mp4"
        talk=talk_av.sh
        if [ "$mode" = vhd ] && [ -f "$samples/long.mp4" ] || [ "$mode" = av-long ] || [ "$mode" = hda-long ]; then
            set -- "$@" "$samples/long.mp4"
        fi
        ;;
esac
case "$mode" in
    mix|vhd|player|player-vhd|formats|formats-vhd)
        set -- "$@" "$build/audio/mixcheck"
        ;;
esac
case "$mode" in
    hda*|mix|player|formats) args="-device intel-hda -device hda-duplex,audiodev=sound -audiodev wav,id=sound,path=$dir/output.wav" ;;
esac
disk=$build/image/syllable.img
afscp=$build/host/afscp
if [ "$mode" = vhd ] || [ "$mode" = player-vhd ] || [ "$mode" = formats-vhd ]; then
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
grep -E '^(av |format |formats |player |pcm |mono |audio |mix )|passed|overlay |video (before|after|paced|client) ' "$dir/run/run/test.out"
