#!/bin/sh
# Each bad input must fail for the intended reason, even after stripping.
set -eu
gcc=$1
check=$(dirname "$0")/check-user-instructions.sh
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/image/root"
file=$work/image/root/sample
reject()
{
    if sh "$check" "$work" "$1" "$gcc" "$2" > "$work/log" 2>&1 ||
        ! grep -Fq "$3" "$work/log"; then
        cat "$work/log" >&2
        echo "Expected rejection of $3 on $1" >&2
        exit 1
    fi
}
cc=$gcc/bin/i386-linux-musl-gcc
# Deliberately link the offending function from an archive.
echo 'sample: paddd %xmm1,%xmm0; ret' | "$cc" -x assembler -c -o "$work/bad.o" -
ar rcs "$work/sample.a" "$work/bad.o"
"$cc" -nostdlib -shared -s -Wl,--whole-archive "$work/sample.a" -Wl,--no-whole-archive -o "$file"
reject i686 "$2" paddd
echo 'sample: pshufb %xmm1,%xmm0; ret' | "$cc" -nostdlib -shared -s -x assembler -o "$file" -
reject sse2 "$2" pshufb
echo 'sample: jmp __truncsfhf2@PLT' | "$cc" -nostdlib -shared -s -x assembler -o "$file" -
reject i686 "$2" 'references SSE2 floating-point helpers'
