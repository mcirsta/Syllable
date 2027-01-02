#!/bin/sh
# sh tools/benchmark-video.sh BUILD SAMPLES [check|quick|bench|overlay|overlay-quick|av|av-long|hda|hda-long|mix|vhd|player|player-vhd|formats|formats-vhd|stress|stress-vhd|outputs|outputs-vhd|pacing|pacing-vhd|commands|resume|soak|release|associations|large]
# vhd prepares a separate, disposable Hyper-V disk with both workloads.
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
build=$(realpath "$1")
samples=$(realpath "$2")
mode=${3:-check}
request=$mode
desktop=OFF
case "$request" in
    outputs-vhd|pacing-vhd) mode=player-vhd ;;
    pacing|commands|resume|soak) mode=player ;;
    outputs) mode=player ;;
    stress-vhd) mode=formats-vhd ;;
    stress|release|large) mode=formats ;;
    associations) mode=formats; desktop=ON ;;
esac
case "$mode" in check|quick|bench|overlay|overlay-quick|av|av-long|hda|hda-long|mix|vhd|player|player-vhd|formats|formats-vhd) ;; *) echo "expected check, quick, bench, overlay, overlay-quick, av[-long], hda[-long], mix, vhd, player[-vhd], formats[-vhd], stress[-vhd], outputs[-vhd], pacing[-vhd], commands, resume, soak, release, associations or large" >&2; exit 2 ;; esac
set -- video_checks av_checks disk_image
case "$request" in pacing*) set -- "$@" pacing_checks mixer_trace cpu_state_dynamic ;; esac
case "$mode" in
    player|player-vhd|formats|formats-vhd) set -- "$@" player_checks ;;
    mix|vhd) set -- "$@" mixer_checks ;;
esac
case "$mode" in formats*) set -- "$@" format_checks ;; esac
[ "$desktop" = OFF ] || set -- "$@" disk_program_desk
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
case "$request" in
    stress|stress-vhd|release|associations|large)
        set -- "$@" "$samples"/h-*
        talk=talk_playback_stress.sh
        ;;
esac
case "$request" in
    commands|resume)
        set -- "$@" "$samples/h-hd.mp4" "$tests/playback-checks.sh"
        talk=talk_pacing.sh
        ;;
    soak)
        set -- "$@" "$samples/h-long.mp4" "$tests/playback-checks.sh"
        talk=talk_pacing.sh
        ;;
    pacing|pacing-vhd)
        if [ "$request" = pacing-vhd ] && [ -f "$samples/h-long.mp4" ]; then
            set -- "$@" "$samples/h-long.mp4"
        fi
        set -- "$@" "$build/playback/pacecheck" "$build/playback/pacetrace" "$build/audio/mixtrace" \
            "$build/cpu_state_dynamic_test/cpu_state" "$tests/playback-checks.sh" \
            "$samples/j-1280x720-60.mp4" \
            "$samples/j-1920x1080-30.mp4" "$samples/j-1920x1080-60.mp4" "$samples/h-hd.mp4"
        talk=talk_pacing.sh
        ;;
    outputs|outputs-vhd)
        set -- "$@" "$samples/h-hd.mp4"
        talk=talk_audio_outputs.sh
        args="-device intel-hda,id=s0 -device hda-duplex,cad=2,bus=s0.0,audiodev=sound"
        args="$args -device ich9-intel-hda,id=s1 -device hda-output,bus=s1.0,audiodev=sound"
        args="$args -audiodev wav,id=sound,path=$dir/output.wav"
        ;;
    associations) set -- "$@" "$build/disk_programs/desk"; args= ;;
    large)
        sh "$(dirname "$0")/playback-large-sample.sh" "$samples" "$dir/cd"
        args="-drive file=$dir/cd.iso,media=cdrom,if=ide,index=1,readonly=on"
        ;;
esac
disk=$build/image/syllable.img
afscp=$build/host/afscp
if [ "$mode" = vhd ] || [ "$mode" = player-vhd ] || [ "$mode" = formats-vhd ]; then
    cp --sparse=always "$disk" "$dir/disk.img"
    sh "$tests/text_mode.sh" "$dir/disk.img"
    # Fixed framebuffer guests expose only their boot mode. This edits
    # the disposable test copy and leaves the installed image alone.
    if [ "$request" = pacing-vhd ] && [ -n "${PACING_MODE:-}" ]; then
        case "$PACING_MODE" in 1280x720|1920x1080) ;; *) echo "expected 1280x720 or 1920x1080" >&2; exit 2 ;; esac
        export MTOOLS_SKIP_CHECK=1
        boot="$dir/disk.img@@1M"
        mcopy -i "$boot" ::/limine.conf "$dir/original.conf"
        sed "/protocol: multiboot1/a\\    resolution: ${PACING_MODE}x32" "$dir/original.conf" > "$dir/limine.conf"
        mcopy -o -i "$boot" "$dir/limine.conf" ::/limine.conf
    fi
    for file do
        "$afscp" -o 17825792 "$dir/disk.img" put "$file" "/${file##*/}"
    done
    qemu-img convert -f raw -O vpc -o subformat=fixed,force_size=on "$dir/disk.img" "$dir/video.vhd"
    exit
fi
IFS=';'
cmake -DCPUS=2 -DCPU_MODEL="${CPU_MODEL:-}" -DDISK="$disk" -DAFSCP="$afscp" \
    -DPROGRAMS="$*" -DTALK="$talk" -DQEMU_ARGS="$args" -DDESKTOP="$desktop" -DTALK_ENV="VIDEO_MODE=$request" \
    -DWORK="$dir/run" -P "$tests/disk_program_test.cmake"
# A console reset can precede a timing line, including on QEMU.
sed 's/\x1b\[[0-9;]*m//g' "$dir/run/run/test.out" |
    grep -E '^(pressure |companion |soak |mix_work |startup |delivery |decoder |refill_irq |gap id=|refills |CPU state |pace |phases |resize |profile |queue |cycles |sustained |extra |preview |av |format |formats |player |pcm |mono |audio |mix )|passed|MediaPlayer|overlay |video (before|after|paced|client) '
