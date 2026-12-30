#!/bin/sh
# Fetches our musl (github.com/mcirsta/musl) at the commit named in
# tools/musl.rev, builds it for i386 and installs it in DIR/CPU/musl-i386.
# Give DIR to CMake as -DSYLLABLE_TOOLCHAINS and CPU as -DSYLLABLE_CPU.
# tools/musl.rev is the musl that the tests are known to pass with: change
# it when the fork moves.
#
# usage: build-musl.sh DIR i686|sse2
set -e
tools=$(cd "$(dirname "$0")" && pwd)
. "$tools/cpu-profile.sh"
rev=$(cat "$tools/musl.rev")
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
    CFLAGS="-O3 -march=$arch -isystem $tools/../system/sys/kernel/headers" \
    --prefix="$dir/musl-i386" --syslibdir="$dir/musl-i386/lib" > configure.log
make -j"$(nproc)" > make.log 2>&1
make install > install.log 2>&1
# the stack protector's __stack_chk_fail_local, which libc.so cannot give
# (ssp_nonshared.c); GCC for musl links it into everything (build-gcc.sh)
gcc -m32 -march="$arch" -O3 -fPIC -fno-stack-protector -c -o ssp_nonshared.o "$tools/ssp_nonshared.c"
ar rcs "$dir/musl-i386/lib/libssp_nonshared.a" ssp_nonshared.o
echo "$cpu" > "$dir/musl-i386/syllable-cpu"
echo "musl: $dir/musl-i386"
