#!/bin/sh
# Optional release fixture. Put the index beyond INT32_MAX without
# moving the media samples. Only for the generated two-second MP4.
set -eu
src=$1/sample.mp4
out=$2
mkdir "$out"
moov=$(LC_ALL=C grep -abo moov "$src" | cut -d: -f1)
start=$((moov-4))
test "$start" -gt 1024
head -c "$start" "$src" >"$out/large.mp4"
printf '\200\000\000\000free' >>"$out/large.mp4"
truncate -s "$((start+2147483648))" "$out/large.mp4"
tail -c "+$((start+1))" "$src" >>"$out/large.mp4"
xorriso -as mkisofs -quiet -R -o "$out.iso" "$out"
