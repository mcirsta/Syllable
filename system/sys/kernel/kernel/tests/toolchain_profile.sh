#!/bin/sh
# Exercise the real configuration checks without changing the installed tools.
set -eu
source=$1
root=$2
cpu=$3
work=$4
case $cpu in
    i686) other=sse2; flag=-msse2 ;;
    sse2) other=i686; flag=-mno-sse2 ;;
    *) exit 1 ;;
esac
mkdir -p "$work"
tmp=$(mktemp -d "$work/fixture.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
reject()
{
    log=$work/$1.log
    if cmake -G Ninja -S "$source" -B "$tmp/$1" -DSYLLABLE_TOOLCHAINS="$tmp" \
        -DSYLLABLE_CPU="$cpu" -DSYLLABLE_BASH_SOURCE="$root" -DSYLLABLE_TOYBOX_SOURCE="$root" \
        -DSYLLABLE_LIBS_SOURCE="$root" -DSYLLABLE_TZDATA_SOURCE="$root" >"$log" 2>&1 ||
        ! tr '\n' ' ' <"$log" | tr -s ' ' | grep -qF "$2"
    then
        cat "$log"
        exit 1
    fi
}
musl=$tmp/$cpu/musl-i386
gcc=$tmp/$cpu/gcc-i386
mkdir -p "$musl" "$gcc/bin"
echo "$other" > "$musl/syllable-cpu"
reject musl "Expected $cpu in"
echo "$cpu" > "$musl/syllable-cpu"
echo "$other" > "$gcc/syllable-cpu"
reject compiler "Expected $cpu in"
echo "$cpu" > "$gcc/syllable-cpu"
real=$root/$cpu/gcc-i386/bin/i386-linux-musl
ln -s "$real-gcc" "$gcc/bin/i386-linux-musl-gcc"
reject sysroot "not in MUSL_PREFIX"
# Use the actual sysroot for the two compiler default checks.
mv "$musl" "$tmp/mismatched"
ln -s "$root/$cpu/musl-i386" "$musl"
for lang in g++ gcc; do
    driver=$gcc/bin/i386-linux-musl-$lang
    if [ -L "$driver" ]; then unlink "$driver"; fi
    printf '#!/bin/sh\nexec "%s" %s "$@"\n' "$real-$lang" "$flag" > "$driver"
    chmod +x "$driver"
    reject "$lang" "does not target 32-bit $cpu"
done
