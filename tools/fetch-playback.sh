#!/bin/sh
# Usage: sh tools/fetch-playback.sh DIR
# FFmpeg 9.1. Verified the upstream release signature with
# FCF986EA15E6E293A5644F10B4322F04D67658D8 before pinning this digest.
set -eu
mkdir -p "$1/dl"
cd "$1"
file=ffmpeg-9.1.tar.xz
if [ ! -f "dl/$file" ]; then
    curl -fsSL "https://ffmpeg.org/releases/$file" -o "dl/$file.part"
    mv "dl/$file.part" "dl/$file"
fi
echo "1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433  dl/$file" | sha256sum -c
[ -d ffmpeg-9.1 ] || tar xf "dl/$file"
