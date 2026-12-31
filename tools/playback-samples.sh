#!/bin/sh
# Host only. Synthetic patterns and a test tone, no downloaded media.
# Usage: sh tools/playback-samples.sh NEW_DIRECTORY [bench]
set -eu
mkdir "$1"
cd "$1"
clip()
{
    ffmpeg -nostdin -v error -f lavfi -i "testsrc2=size=$1:rate=$2" \
        -f lavfi -i sine=sample_rate=48000:frequency=880 -t 2 \
        -c:v libx264 -preset veryfast -pix_fmt yuv420p -g "$2" -bf 3 \
        -threads 2 -c:a aac -ac 2 "$3"
}
clip 160x96 24 sample.mp4
ffmpeg -nostdin -v error -i sample.mp4 -map 0:v:0 -c copy sample.mkv
ffmpeg -nostdin -v error -i sample.mp4 -map 0:a:0 -c copy -f mp4 sample.m4a
head -c 128 sample.mp4 >broken.mp4
if [ "${2:-}" = bench ]; then
    clip 1280x720 60 hd.mp4
    clip 1920x1080 30 fullhd.mp4
fi
