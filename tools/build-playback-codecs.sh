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
    patch -F0 -p1 < "$here/ffmpeg-codecs-pic.patch"
    # These four i386 kernels use at most six GP registers. Reserve
    # r6 for one PC base per entry, including macro-generated routines.
    for file in simple_idct vp8dsp_loopfilter vp9itxfm vp9lpf; do
        sed -E -i '
            /^cglobal / {
                s/^(cglobal [^,]+, [0-9]+, )[^,]+,/\17,/
                a\    PIC_BASE r6
            }
            s/\[(coeffs|wm1010|d40000|p[bwd]_|mask_mix)/[picaddr + \1/g
        ' "libavcodec/x86/$file.asm"
    done
    # Keep the 16-bit transform's shared template untouched.
    sed 's/\[pw_/[picaddr + pw_/g' libavcodec/x86/vp9itxfm_template.asm >libavcodec/x86/vp9itxfm_pic.asm
    sed -i 's/vp9itxfm_template.asm/vp9itxfm_pic.asm/' libavcodec/x86/vp9itxfm.asm
    # Each MPEG audio transform reserves a register for the same PIC base.
    sed -i -e 's/\[ps_/[picaddr + ps_/g' -e 's/\[costabs/[picaddr + costabs/g' \
        libavcodec/x86/dct32.asm libavcodec/x86/imdct36.asm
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
    --disable-everything --enable-demuxer=mov,matroska,mp3,flac,wav,ogg,avi,mpegps,mpegts,mpegvideo \
    --enable-decoder=h264,aac,mp3float,mp2float,flac,pcm_u8,pcm_s16le,pcm_s24le,pcm_s32le,pcm_f32le,vorbis,opus \
    --enable-decoder=mpeg1video,mpeg2video,mpeg4,vp8,vp9,hevc \
    --enable-parser=h264,aac,mpegaudio,flac,vorbis,opus,mpegvideo,mpeg4video,vp8,vp9,hevc --enable-protocol=file --enable-pthreads \
    --disable-avx --disable-sse3 --optflags="$opt" --disable-debug \
    --extra-cflags="-isystem $headers -ffunction-sections -fdata-sections"
make -j"$jobs"
make install
