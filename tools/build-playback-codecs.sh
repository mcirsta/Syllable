#!/bin/sh
# SRC BUILD CROSS_PREFIX HEADERS OPTIMIZATION JOBS native|shared
set -eu
src=$1
build=$2
cross=$3
headers=$4
opt=$5
jobs=$6
case $7 in
    native|shared) ;;
    *) exit 2 ;;
esac
here=$(dirname "$(realpath "$0")")
test "$(cat "$src/RELEASE")" = 9.1
mkdir -p "$build"
cd "$build"
tree=$(mktemp -d "$build/source.XXXXXX")
trap 'rm -rf "$tree"' EXIT
cp -R "$src/." "$tree/"
cd "$tree"
patch -F0 -p1 < "$here/ffmpeg-cpu.patch"
if [ "$7" = shared ]; then
    # Keep upstream assembly untouched in the fixed-address reference.
    patch -F0 -p1 < "$here/ffmpeg-i386-pic.patch"
    # The three new swresample NASM objects address read-only tables
    # absolutely on i386. Keep the codec assembly and use the portable
    # resampler in the DSO. The native reference keeps both.
    for file in audioconvert rematrix resample_dsp; do
        srcfile=libswresample/$file.c
        grep -qx '#if ARCH_X86 && HAVE_X86ASM' "$srcfile"
        sed -i 's/^#if ARCH_X86 && HAVE_X86ASM$/#if ARCH_X86_64 \&\& HAVE_X86ASM/' "$srcfile"
    done
fi
# Use the profile GCC's default architecture. Keep runtime x86 dispatch.
./configure --prefix="$build/sdk" --enable-cross-compile --target-os=linux \
    --arch=x86_32 --enable-x86asm --cross-prefix="$cross" --enable-pic --enable-static --disable-shared \
    --pkg-config=false --disable-programs --disable-doc --disable-autodetect --disable-network \
    --disable-avdevice --disable-avfilter --disable-swscale --enable-swresample \
    --disable-everything --enable-demuxer=mov,matroska --enable-decoder=h264,aac \
    --enable-parser=h264,aac --enable-protocol=file --enable-pthreads \
    --disable-avx --disable-sse3 --optflags="$opt" --disable-debug \
    --extra-cflags="-isystem $headers -ffunction-sections -fdata-sections"
make -j"$jobs"
make install
