#!/bin/sh
# Manual only. Run after playback-samples.sh video and format-samples.sh.
set -eu
cd "$1"
ff() { ffmpeg -nostdin -v error "$@"; }
pattern() { ff -f lavfi -i "testsrc2=size=640x360:rate=25" -t 10 -g 50 -threads 3 "$@"; }
pattern -c:v mpeg2video -bf 2 -q:v 5 h-mpeg2.mpg
pattern -c:v libvpx -speed 4 -b:v 1M h-vp8.webm
pattern -c:v libvpx-vp9 -speed 4 -b:v 1M h-vp9.webm
pattern -c:v libx265 -preset veryfast -pix_fmt yuv420p10le -x265-params pools=3:log-level=error h-main10.mp4
movie()
{
    ff -f lavfi -i "testsrc2=size=$1:rate=30" -f lavfi -i sine=sample_rate=48000         -t "$2" -c:v libx264 -preset veryfast -g 60 -bf 3 -threads 3 -b:v "$3"         -c:a aac -ac 2 -b:a 64k "$4"
}
movie 1280x720 30 1800k h-hd.mp4
movie 320x180 300 300k h-long.mp4
# Genuine containers for every remaining registered extension.
ff -i sample.mp4 -c copy h-test.mov
ff -i sample.mp4 -c copy -f mp4 h-test.m4v
ff -i sample.m4a -c copy h-test.mka
ff -i sample.m4a -c:a mp2 h-test.mp2
cp g-test.ogg h-test.oga
cp g-mpeg1.mpg h-test.mpeg
cp g-mpeg2.ts h-test.mts
ff -i g-mpeg2.ts -c copy -mpegts_m2ts_mode 1 h-test.m2ts
cat g-mpeg2.ts g-mpeg2.ts >h-restart.ts
ff -i sample.mp4 -frames:v 1 -c:v mjpeg cover.jpg
ff -i g-test.mp3 -i cover.jpg -map 0:a -map 1:v -c copy \
    -disposition:v attached_pic -id3v2_version 3 h-cover.mp3
ff -i sample.mp4 -f lavfi -i anullsrc=cl=5.1:r=48000 -t 2 \
    -map 0:v -map 0:v -map 1:a -map 0:a -c copy -c:a:0 aac \
    -disposition:a:0 default -disposition:a:1 0 -metadata title="$(printf '%0511d' 0)ééé" \
    -metadata artist="$(printf 'Tést\nartist')" h-switch.mkv
ff -f lavfi -i testsrc2=size=160x96:rate=25 -f lavfi -i sine=sample_rate=48000 -t 5 \
    -vf 'setpts=PTS+gte(T\,2)/TB' -af 'asetpts=PTS+gte(T\,2)/TB' -fps_mode passthrough \
    -g 12 -c:v mpeg2video -c:a mp2 h-gap.ts
ff -i sample.mp4 -c copy -movflags faststart h-intact.mp4
head -c "$(( $(wc -c <h-intact.mp4) / 2 ))" h-intact.mp4 >h-cut.mp4
ff -i sample.mp4 -map 0:v -c copy -bsf:v 'noise=amount=if(eq(n\,11)\,1\,0)' h-noise.mp4
