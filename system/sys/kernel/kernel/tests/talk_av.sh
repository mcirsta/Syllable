# Stage 3D only. Never called by the normal test suite.
. "${talk%/*}/desktop.sh"
if [ "$VIDEO_MODE" = hda ] || [ "$VIDEO_MODE" = hda-long ]; then
    say '/boot/pcm /dev/audio/hda_*_pcm; echo pcm$((42+$?))\n'
    expect 'pcm42' 30
fi
start_server
say "export LD_LIBRARY_PATH=/boot; /boot/videotest --$VIDEO_MODE; echo sync\$((42+\$?))\n"
expect 'sync42' 420
