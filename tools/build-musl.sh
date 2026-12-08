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
rev=$(cat "$(cd "$(dirname "$0")" && pwd)/musl.rev")
mkdir -p "$1"
cd "$1"
dir=$(pwd)
rm -rf musl musl-build musl-i386
git init -q musl
git -C musl fetch -q --depth 1 https://github.com/mcirsta/musl.git "$rev"
git -C musl checkout -q FETCH_HEAD
mkdir musl-build
cd musl-build
../musl/configure CC="gcc -m32" AR=ar RANLIB=ranlib --target=i386 \
    --prefix="$dir/musl-i386" --syslibdir="$dir/musl-i386/lib" > configure.log
make -j"$(nproc)" > make.log 2>&1
make install > install.log 2>&1
echo "musl: $dir/musl-i386"
