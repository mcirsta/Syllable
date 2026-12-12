#!/bin/sh
# Fetches our musl (github.com/mcirsta/musl) at the commit named in
# tools/musl.rev, builds it for i386 and installs it in DIR/musl-i386.
# Give that directory to the kernel build as -DMUSL_PREFIX.
# tools/musl.rev is the musl that the tests are known to pass with: change
# it when the fork moves.
#
# usage: build-musl.sh DIR
set -e
[ $# -eq 1 ] || { echo "usage: $0 DIR" >&2; exit 2; }
tools=$(cd "$(dirname "$0")" && pwd)
rev=$(cat "$tools/musl.rev")
mkdir -p "$1"
cd "$1"
dir=$(pwd)
rm -rf musl musl-build musl-i386
git init -q musl
git -C musl fetch -q --depth 1 https://github.com/mcirsta/musl.git "$rev"
git -C musl checkout -q FETCH_HEAD
mkdir musl-build
cd musl-build
# Syllable's own calls (src/syllable) are declared in the kernel's headers
# for programs, with the kernel's types: musl has no copy of them.
# musl optimizes most of itself for size unless CFLAGS names a level:
# ours is -O3, never for size (owner, 2026-12-12).
../musl/configure CC="gcc -m32" AR=ar RANLIB=ranlib --target=i386 \
    CFLAGS="-O3 -isystem $tools/../system/sys/kernel/headers" \
    --prefix="$dir/musl-i386" --syslibdir="$dir/musl-i386/lib" > configure.log
make -j"$(nproc)" > make.log 2>&1
make install > install.log 2>&1
# the stack protector's __stack_chk_fail_local, which libc.so cannot give
# (ssp_nonshared.c); GCC for musl links it into everything (build-gcc.sh)
gcc -m32 -O3 -fPIC -fno-stack-protector -c -o ssp_nonshared.o "$tools/ssp_nonshared.c"
ar rcs "$dir/musl-i386/lib/libssp_nonshared.a" ssp_nonshared.o
echo "musl: $dir/musl-i386"
