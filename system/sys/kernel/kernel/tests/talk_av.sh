# Stages 3D and 3E only. Never called by the normal test suite.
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
start_server
say "export LD_LIBRARY_PATH=/boot; /boot/videotest --$VIDEO_MODE; echo sync\$((42+\$?))\n"
expect 'sync42' 420
