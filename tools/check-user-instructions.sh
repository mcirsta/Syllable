#!/bin/sh
# Check installed code against matching unstripped files and reviewed guards.
set -eu
build=$(realpath "$1")
cpu=$2
gcc=$3
musl=$4
root=$build/image/root
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
helper='__(divhc3|extendhftf2|floatbitintbf|floatbitinthf|mulhc3|trunc(df|sf|tf|xf)(bf|hf)2|trunchfbf2)'
count=0
find "$root" -type f > "$work/files"
while IFS= read -r file
do
    objdump -f "$file" > "$work/header" 2>/dev/null || continue
    grep -q 'file format elf32-i386' "$work/header" || continue
    rel=$(realpath --relative-to="$root" "$file")
    source=$file
    kind=ordinary
    case "$rel" in
    usr/bin/appserver) source=$build/appserver-root/bin/appserver; kind=renderer ;;
    usr/lib/libjpeg.so.62) source=$build/libs/lib/libjpeg.so.62; kind=jpeg ;;
    usr/lib/libgcc_s.so.1) source=$gcc/i386-linux-musl/lib/libgcc_s.so.1; kind=gcc ;;
    usr/lib/libstdc++.so.6) source=$gcc/i386-linux-musl/lib/libstdc++.so.6; kind=cxx ;;
    lib/ld-musl-i386.so.1) source=$musl/lib/libc.so; kind=musl ;;
    esac
    if [ "$source" != "$file" ]; then
        objcopy -O binary --only-section=.text "$source" "$work/source"
        objcopy -O binary --only-section=.text "$file" "$work/installed"
        cmp "$work/source" "$work/installed"
    fi
    if [ "$cpu" = i686 ] && [ "$kind" != gcc ]; then
        nm -D "$file" 2>/dev/null > "$work/names" || :
        if grep -E "$helper" "$work/names"; then
            echo "$rel references SSE2 floating-point helpers" >&2
            exit 1
        fi
    fi
    objdump -d --no-show-raw-insn "$source" > "$work/dis"
    awk -v cpu="$cpu" -v kind="$kind" -v file="$rel" -v helper="$helper" '
    />:/ { fn=$2; if(fn !~ /^<\.\.@/) parent=fn }
    /^[[:space:]]*[0-9a-f]+:/ {
        op=$2
        optional=($0 ~ /%[xyz]mm[0-9]|%mm[0-9]/ ||
          op ~ /^(femms|emms|ldmxcsr|stmxcsr|[lsm]fence|clflush|movnti|prefetch.*|xgetbv|rdrand|rdseed|popcnt|lzcnt|crc32|movbe)$/ || op ~ /^v[a-z]/)
        if(!optional) next
        if(kind=="jpeg" && parent ~ /^<jsimd_/) next
        if(kind=="musl" && fn ~ /^<(feclearexcept|__fesetround|fegetenv|fesetenv|fetestexcept)>/) next
        if(kind=="gcc" && fn ~ ("^<" helper "(@|>)")) next
        if(kind=="cxx" && fn ~ /__x86_(rdrand|rdseed)/ && op ~ /^(rdseed|rdrand)$/) next
        if(kind=="renderer" && fn ~ /^<_ZN6pixels.*SSE2/ && $0 !~ /%[yz]mm/) next
        if(kind=="renderer" && ($0 ~ /%mm[0-7]/ || op=="emms") &&
            fn ~ /blit_convert_copy|FillAlpha32|RenderGlyph|BltBitmap|mmx_/) next
        if(cpu=="sse2" && $0 !~ /%[yz]mm/ && op !~ /^v[a-z]/ &&
            op !~ /^(xgetbv|rdrand|rdseed|popcnt|lzcnt|crc32|movbe)$/) next
        print file,fn,$0
        bad=1
    }
    END {exit bad}
    ' "$work/dis" || exit 1
    count=$((count+1))
done < "$work/files"
[ "$count" -gt 0 ]
echo "$cpu: checked $count installed ELF files and their reviewed SIMD exceptions"
