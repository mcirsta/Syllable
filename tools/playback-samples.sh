#!/bin/sh
# Host only. Synthetic patterns and a test tone, no downloaded media.
# Usage: sh tools/playback-samples.sh NEW_DIRECTORY [bench|video [long]]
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
if [ "${2:-}" = bench ] || [ "${2:-}" = video ]; then
    clip 1280x720 60 hd.mp4
    clip 1920x1080 30 fullhd.mp4
fi
if [ "${2:-}" = video ]; then
    ffmpeg -nostdin -v error -i sample.mp4 -map 0:v -map 0:a -map 0:a -metadata title="Syllable tracks" \
        -metadata artist=Test -metadata:s:a:0 language=eng -metadata:s:a:1 language=deu -c copy multi.mkv
    ffmpeg -nostdin -v error -f lavfi -i sine=sample_rate=44100:frequency=700 -t 0.5 -c:a aac -f mp4 mono.m4a
    ffmpeg -nostdin -v error -t 1 -i sample.mp4 -i sample.mp4 -map 0:a -map 1:v -c copy short-a.mp4
    ffmpeg -nostdin -v error -t 1 -i sample.mp4 -i sample.mp4 -map 0:v -map 1:a -c copy short-v.mp4
    if [ "${3:-}" = long ]; then
        ffmpeg -nostdin -v error -f lavfi -i testsrc2=size=160x96:rate=24 \
            -f lavfi -i sine=sample_rate=48000:frequency=880 -t 120 -c:v libx264 -preset veryfast \
            -pix_fmt yuv420p -g 24 -bf 3 -threads 2 -c:a aac -ac 2 long.mp4
    fi
    ffmpeg -nostdin -v error -f lavfi -i "testsrc2=size=160x96:rate=10" -frames:v 8 \
        -vf 'setsar=4/3,setpts=N+max(0\,N-4)' -fps_mode vfr -color_range pc \
        -colorspace bt709 -chroma_sample_location center -c:v libx264 -bf 0 variable.mp4
    for args in '854x480 24 sd' '3840x2160 30 uhd' '1920x1080 60 fast'; do
        set -- $args
        ffmpeg -nostdin -v error -f lavfi -i "testsrc2=size=$1:rate=$2" -t 2 \
            -c:v libx264 -preset veryfast -pix_fmt yuv420p -g "$2" -bf 3 -threads 4 "$3.mp4"
    done
fi
