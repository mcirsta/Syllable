#!/bin/sh
# Usage: sh tools/fetch-playback.sh DIR
# FFmpeg 9.1. Verified the upstream release signature with
# FCF986EA15E6E293A5644F10B4322F04D67658D8 before pinning this digest.
set -eu
checks=$(dirname "$(readlink -f "$0")")/ffmpeg.sha256
mkdir -p "$1/dl"
cd "$1"
file=ffmpeg-9.1.tar.xz
if [ ! -f "dl/$file" ]; then
    curl -fsSL "https://ffmpeg.org/releases/$file" -o "dl/$file.part"
    mv "dl/$file.part" "dl/$file"
fi
(cd dl && sha256sum -c "$checks")
[ -d ffmpeg-9.1 ] || tar xf "dl/$file"
