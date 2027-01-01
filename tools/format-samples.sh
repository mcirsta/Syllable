#!/bin/sh
# Additional synthetic fixtures for the manual formats and formats-vhd modes.
# Use a host FFmpeg with libmp3lame, libopus, libvorbis, libvpx and libx265.
set -eu
cd "$1"
tone()
{
    ffmpeg -nostdin -loglevel error -f lavfi -i sine=sample_rate=48000:frequency=880 \
        -t 2 -ac 2 -c:a "$1" "g-$2"
}
tone pcm_s16le s16.wav
tone pcm_s24le s24.wav
tone pcm_s32le s32.wav
tone pcm_f32le float.wav
tone pcm_u8 u8.wav
tone flac test.flac
tone libmp3lame test.mp3
tone libvorbis test.ogg
tone libopus test.opus
# Also exercise a packed mono stream at a different rate.
ffmpeg -nostdin -loglevel error -f lavfi -i sine=sample_rate=44100:frequency=880 \
    -t 2 -c:a pcm_s16le g-mono.wav
movie()
{
    name=$1
    shift
    ffmpeg -nostdin -loglevel error -f lavfi -i testsrc2=size=320x180:rate=25 \
        -f lavfi -i sine=sample_rate=48000:frequency=880 -t "$duration" -ac 2 -g 12 -threads:v 2 "$@" "g-$name"
}
# Seek beyond the MPEG preroll so the decoder starts mid-stream.
duration=6
movie mpeg1.mpg -c:v mpeg1video -bf 2 -c:a mp2
movie mpeg2.ts -c:v mpeg2video -bf 2 -c:a mp2
duration=2
movie part2.avi -c:v mpeg4 -bf 2 -c:a libmp3lame
movie vp8.webm -c:v libvpx -deadline realtime -c:a libvorbis
movie vp9.webm -c:v libvpx-vp9 -deadline realtime -cpu-used 4 -c:a libopus
movie hevc.mp4 -c:v libx265 -preset fast -x265-params pools=2:log-level=error -c:a aac
movie main10.mp4 -c:v libx265 -pix_fmt yuv420p10le -preset fast -x265-params pools=2:log-level=error -c:a aac
# A/V benchmarks use the same duration as the Stage 3F H.264 clips.
hd()
{
    name=$1
    shift
    ffmpeg -nostdin -loglevel error -f lavfi -i testsrc2=size=1280x720:rate=30 \
        -f lavfi -i sine=sample_rate=48000:frequency=880 -t 2 -ac 2 -g 30 -threads:v 4 "$@" "g-$name"
}
hd hd-vp9.webm -c:v libvpx-vp9 -b:v 3M -deadline good -cpu-used 4 -c:a libopus
hd hd-hevc.mp4 -c:v libx265 -preset fast -x265-params pools=4:log-level=error -c:a aac
hd hd-main10.mp4 -c:v libx265 -pix_fmt yuv420p10le -preset fast -x265-params pools=4:log-level=error -c:a aac
