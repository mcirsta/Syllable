#!/bin/sh
# Fetches zlib 1.4, libpng 1.6.59, FreeType 2.15.0 and libjpeg-turbo 3.2.1,
# the libraries that text and pictures are drawn with, checks them against
# tools/libs.sha256, and unpacks them in DIR. Give DIR to the kernel build
# as -DSYLLABLE_LIBS_SOURCE.
#
# The sums are of the files as first fetched (2026-12-12): zlib's matched
# the one on zlib.net and had a good signature from Mark Adler, FreeType's
# a good one from Werner Lemberg. libpng publishes no signature for 1.6.59;
# its file had the same contents as the release's tag on GitHub, file for
# file. libjpeg-turbo's (2026-12-16) had a good signature from its project,
# whose key is on GitHub as the file is.
#
# usage: fetch-libs.sh DIR
set -e
[ $# -eq 1 ] || { echo "usage: $0 DIR" >&2; exit 2; }
sums=$(cd "$(dirname "$0")" && pwd)/libs.sha256
mkdir -p "$1/dl"
cd "$1/dl"
while read -r sum file; do
    [ -f "$file" ] && continue
    case $file in
        zlib-*) curl -sSfLO "https://zlib.net/$file" ;;
        libpng-*) curl -sSfLO "https://download.sourceforge.net/libpng/$file" ;;
        libjpeg-turbo-*) curl -sSfLO "https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.2.1/$file" ;;
        freetype-*) curl -sSfLO "https://download.savannah.gnu.org/releases/freetype/$file" ;;
    esac
done < "$sums"
sha256sum -c --quiet "$sums"
cd ..
while read -r sum file; do
    rm -rf "${file%.tar.*}"
    tar xf "dl/$file"
done < "$sums"
echo "libraries' source: $(pwd)"
