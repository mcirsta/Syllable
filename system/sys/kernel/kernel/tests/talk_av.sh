# Stages 3D to 3G only. Never called by the normal test suite.
. "${talk%/*}/desktop.sh"
if [ "$VIDEO_MODE" = mix ] || [ "$VIDEO_MODE" = hda ] || [ "$VIDEO_MODE" = hda-long ]; then
    say '/boot/pcm /dev/audio/hda_*_pcm; echo pcm$((42+$?))\n'
    expect 'pcm42' 30
fi
if [ "$VIDEO_MODE" = mix ]; then
    say '/boot/mixcheck --hda; echo mixend$((42+$?))\n'
    expect 'mixend42' 120
    VIDEO_MODE=hda
fi
if [ "$VIDEO_MODE" = formats ]; then
    say '/boot/pixels && /boot/formats && /boot/formatfast; echo codecs$((42+$?))\n'
    expect 'codecs42' 240
    VIDEO_MODE=player
fi
start_server
if [ "$VIDEO_MODE" = player ]; then
    check_launch=yes
    say '/boot/playercheck; echo played$((42+$?))\n'
    expect 'played42' 180
    VIDEO_MODE=hda
fi
say "export LD_LIBRARY_PATH=/boot; /boot/videotest --$VIDEO_MODE; echo sync\$((42+\$?))\n"
expect 'sync42' 420
if [ "${check_launch:-}" = yes ]; then
    # Cover the installed main entry point and the application/window
    # lock order on a second launch with saved settings.
    for run in 1 2; do
        say 'MediaPlayer /boot/sample.m4a & mp=$!; sleep 2; kill -0 "$mp" && echo opened$((40+2))\n'
        expect 'opened42' 20
        key q
        say 'wait "$mp"; echo closed$((42+$?))\n'
        expect 'closed42' 20
    done
fi
