#!/bin/sh
# Local, synthetic H.264 and stereo AAC. Use a separate directory for long runs.
set -eu
cd "$1"
case "${2:-short}" in
    short) seconds=10 ;;
    release) seconds=30 ;;
    *) exit 2 ;;
esac
for spec in '1280x720 60' '1920x1080 30' '1920x1080 60'; do
    set -- $spec
    ffmpeg -nostdin -v error -n -f lavfi -i "testsrc2=size=$1:rate=$2" \
        -f lavfi -i sine=sample_rate=48000:frequency=880 -t "$seconds" \
        -c:v libx264 -preset veryfast -pix_fmt yuv420p -g "$2" -bf 3 -threads 4 \
        -b:v 3500k -c:a aac -ac 2 -b:a 64k "j-$1-$2.mp4"
done
