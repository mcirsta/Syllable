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
helper='__(bid_extendhftd|bid_trunctdhf|divhc3|extendhftf2|floatbitintbf|floatbitinthf|mulhc3|trunc(df|sf|tf|xf)(bf|hf)2|trunchfbf2)'

check_code()
{
    kind=$1
    source=$2
    rel=$3
    if [ "$cpu" = i686 ] && [ "$kind" != gcc ]; then
        case "$source" in
        *.a) nm -u "$source" > "$work/names" 2>/dev/null ;;
        *) nm -D "$source" > "$work/names" 2>/dev/null ;;
        esac
        if grep -E "$helper" "$work/names"; then
            echo "$rel references SSE2 floating-point helpers" >&2
            exit 1
        fi
    fi
    objdump -d --no-show-raw-insn "$source" > "$work/dis"
    awk -v cpu="$cpu" -v kind="$kind" -v file="$rel" -v helper="$helper" '
    /file format/ {fn=parent=""; member=$1}
    />:/ { fn=$2; if(fn !~ /^<\.\.@/) parent=fn }
    /^[[:space:]]*[0-9a-f]+:/ {
        op=$2
        # GCC may generate SSE2 throughout the fast edition. Later SIMD,
        # optional integer instructions and state extensions need review.
        newer=(op ~ /^(v[a-z]|aes|sha[0-9]|pclmul|gf2p8|xsave|xrstor|xgetbv|rdtscp|popcnt|lzcnt|crc32|movbe|adcx|adox|mulx|pdep|pext$|bextr|bzhi|sarx|shlx|shrx|rorx|andn$|bls[irm])/ ||
               op ~ /^(addsub|hadd|hsub|lddqu|movddup|movshdup|movsldup|pabs|palignr|phadd|phsub|pmaddub|pmulhr|pshufb|psign|blend|dpp|extractps|insertps|movntdqa|mpsadbw|packusdw|pblend|pcmpeqq|pcmpgtq|pcmp[ei]str|pextr[bdq]|pinsr[bdq]|pmax(sb|uw|[su]d)|pmin(sb|uw|[su]d)|pmov[sz]x|pmulld|pmuldq|ptest|round|phminposuw)/ ||
               $0 ~ /%[yz]mm[0-9]|%k[0-7]/)
        if(kind=="jpeg" && parent ~ /^<jsimd_.*_avx2/) next
        if(kind=="cxx" && fn ~ /__x86_(rdrand|rdseed)/ && op ~ /^(rdseed|rdrand)$/) next
        if(kind=="gcc" && member=="cpuinfo.o:" && fn=="<__cpu_indicator_init>:" && op=="xgetbv") next
        # FFmpeg links its CPUID helpers together. The AVX-disabled
        # configuration has no caller of ff_cpu_xgetbv.
        if(kind=="playback" && fn=="<ff_cpu_xgetbv>:" && op=="xgetbv") next
        if(newer || op ~ /^(rdrand|rdseed)$/) {
            print file,fn,$0
            bad=1
            next
        }
        if(cpu=="sse2") next
        if($0 !~ /%xmm[0-9]|%mm[0-9]/ &&
           op !~ /^(femms|emms|ldmxcsr|stmxcsr|[lsm]fence|clflush|movnti|prefetch.*|fxsave|fxrstor)$/) next
        # Runtime dispatch is masked by kernel capabilities in both
        # video.cpp and ffmpeg-cpu.patch. emms_c checks AV_CPU_FLAG_MMX.
        if(kind=="playback") {
            if(fn ~ /^<ff_.*_(mmx|mmxext|sse|sse2)>:$/) next
            if(fn ~ /^<_ZN12_GLOBAL__N_1L(6pair32|7halfMMX|8narrow10)E/) next
            # FFmpeg mpadsp and MPEG-2 unquantize require INLINE_SSE
            # and INLINE_SSE2 respectively, behind the same CPU mask.
            if(fn ~ /^<(apply_window(\.constprop\.[0-9]+)?|apply_window_mp3|dct_unquantize_mpeg2_intra_sse2)>:$/) next
            if(op=="emms" && fn ~ /^<(ff_draw_horiz_band|ff_mpv_frame_end|ff_faanidct(_put|_add)?)>:$/) next
            if(op=="emms" && fn ~ /^<(avcodec_default_execute2?|ff_decode_receive_frame_internal|ff_h264_draw_horiz_band|ff_h264_field_end)>:$/) next
        }
        if(kind=="jpeg" && parent ~ /^<jsimd_/) next
        if(kind=="musl" && op ~ /^(ldmxcsr|stmxcsr)$/ &&
            fn ~ /^<(feclearexcept|__fesetround|fegetenv|fesetenv|fetestexcept)>/) next
        if(kind=="gcc" && fn ~ ("^<" helper "(@|>)")) next
        # The static decimal division objects also manipulate MXCSR.
        # Installed binaries using them must still pass the ordinary scan.
        if(kind=="gcc" && member ~ /^bid(64|128)_div.o:$/ && op ~ /^(ldmxcsr|stmxcsr)$/) next
        if(kind=="renderer" && fn ~ /^<_ZN6pixels.*SSE2/) next
        if(kind=="renderer" && ($0 ~ /%mm[0-7]/ || op=="emms") &&
            fn ~ /blit_convert_copy|FillAlpha32|RenderGlyph|BltBitmap|mmx_/) next
        print file,fn,$0
        bad=1
    }
    END {exit bad}
    ' "$work/dis" || exit 1
}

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
    usr/lib/libplayback.so.1) source=$build/playback/libplayback.so.1.full; kind=playback ;;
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
    check_code "$kind" "$source" "$rel"
    count=$((count+1))
done < "$work/files"
[ "$count" -gt 0 ]

# Check the libraries supplied for static linking too. Keep this after
# the image scan, which also sees code extracted from other archives.
libgcc=$("$gcc/bin/i386-linux-musl-gcc" -print-libgcc-file-name)
check_code gcc "$libgcc" libgcc.a
check_code gcc "$(dirname "$libgcc")/libgcc_eh.a" libgcc_eh.a
check_code musl "$musl/lib/libc.a" libc.a
for name in libstdc++ libsupc++ libstdc++fs libstdc++exp libatomic; do
    check_code cxx "$gcc/i386-linux-musl/lib/$name.a" "$name.a"
done
echo "$cpu: checked $count installed ELF files and eight runtime archives"
