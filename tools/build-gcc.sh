#!/bin/sh
# Builds GCC 16.2.0 and binutils 2.47 for i386-linux-musl, against the musl
# that build-musl.sh installed in DIR/musl-i386, and installs them in
# DIR/gcc-i386: i386-linux-musl-gcc and -g++, with libgcc and libstdc++ for
# our musl. Run build-musl.sh DIR first.
#
# The sources come from ftp.gnu.org and are checked against
# tools/gcc-16.2.0.sha256 and tools/binutils-2.47.sha256, the sums of the
# files whose GNU signatures were good when we first fetched them.
#
# The compiler makes code for x86-64-class processors in 32-bit mode by
# default, and protects the stack of every function that needs it, as the
# build host's gcc -m32 does (Arch builds it so). For that it links
# libssp_nonshared.a, which build-musl.sh installs, into everything: the
# one patch in tools/gcc-patches.
#
# libgcc and libstdc++ are optimized with -O3, never for size (owner,
# 2026-12-12), and libstdc++ has no time-zone database of its own:
# std::chrono reads the system's, in /usr/share/zoneinfo, whose tzdata.zi
# the kernel build makes. Both ABIs of std::string are kept (owner,
# 2026-12-12): --disable-libstdcxx-dual-abi would keep only the old one,
# and GCC has no option that keeps only the new.
#
# usage: build-gcc.sh DIR
set -e
[ $# -eq 1 ] || { echo "usage: $0 DIR" >&2; exit 2; }
tools=$(cd "$(dirname "$0")" && pwd)
gnu=https://ftp.gnu.org/gnu
target=i386-linux-musl
mkdir -p "$1/dl"
cd "$1"
dir=$(pwd)
[ -d musl-i386 ] || { echo "$0: no $dir/musl-i386: run build-musl.sh $1 first" >&2; exit 1; }

cd dl
[ -f binutils-2.47.tar.xz ] || curl -sSfO "$gnu/binutils/binutils-2.47.tar.xz"
[ -f gcc-16.2.0.tar.xz ] || curl -sSfO "$gnu/gcc/gcc-16.2.0/gcc-16.2.0.tar.xz"
sha256sum -c --quiet "$tools/binutils-2.47.sha256"
sha256sum -c --quiet "$tools/gcc-16.2.0.sha256"
cd ..

rm -rf binutils-2.47 gcc-16.2.0 binutils-build gcc-build gcc-i386
tar xJf dl/binutils-2.47.tar.xz
tar xJf dl/gcc-16.2.0.tar.xz
for p in "$tools"/gcc-patches/*.patch; do
    patch -s -d gcc-16.2.0 -p1 < "$p"
done

mkdir binutils-build
cd binutils-build
../binutils-2.47/configure --target=$target --prefix="$dir/gcc-i386" \
    --with-sysroot="$dir/musl-i386" --disable-nls --disable-werror \
    --disable-multilib --disable-gdb --disable-gdbserver --disable-gprofng \
    --disable-sim > configure.log
make -j"$(nproc)" > make.log 2>&1
make install > install.log 2>&1
cd ..

# musl's headers are in DIR/musl-i386/include, not .../usr/include
PATH="$dir/gcc-i386/bin:$PATH"
export PATH
mkdir gcc-build
cd gcc-build
../gcc-16.2.0/configure --target=$target --prefix="$dir/gcc-i386" \
    --with-sysroot="$dir/musl-i386" --with-native-system-header-dir=/include \
    --enable-languages=c,c++ --with-arch=x86-64 --with-tune=generic \
    --enable-default-ssp \
    --disable-multilib --disable-nls --disable-libsanitizer --disable-libgomp \
    --disable-libquadmath --disable-libitm --disable-libvtv --disable-libssp \
    --with-libstdcxx-zoneinfo=/usr/share/zoneinfo --disable-libstdcxx-pch \
    CFLAGS_FOR_TARGET="-O3 -g" CXXFLAGS_FOR_TARGET="-O3 -g" \
    > configure.log
make -j"$(nproc)" > make.log 2>&1
make install > install.log 2>&1
cd ..
rm -rf binutils-2.47 gcc-16.2.0
echo "gcc: $dir/gcc-i386/bin/$target-gcc"
