#!/bin/sh
# The kernel manages FPU state but must never compute with it. Include the
# modules and libgcc helpers in this check. RDRAND has a separate CPUID gate.
set -eu
dump=$(mktemp)
trap 'rm -f "$dump"' EXIT
"$1" -d --no-show-raw-insn "$2" > "$dump"
find "$3" -type f -exec "$1" -d --no-show-raw-insn {} + >> "$dump"
awk '
/file format/ { file=$1 }
/>:/ { fn=$2 }
/^[[:space:]]*[0-9a-f]+:/ {
    op=$2
    if (op ~ /^(fxsave|fxrstor|frstor|fnsave|fnclex|fwait)$/ && file == kernel && fn ~ /^<(save_i387|restore_i387|discard_fpu_state|snapshot_fpu_state|save_fpu_state|load_fpu_state|cpu_mxcsr_mask)([.>])/)
        next
    if ($0 ~ /%([xyz]mm|mm)[0-9]/ || op ~ /^(f[a-z0-9]+|emms|[lsm]fence|clflush|movnti|ldmxcsr|stmxcsr|xsave|xrstor|vzeroupper|vzeroall|popcnt|rdtscp|prefetch.*)$/) {
        print file, fn, $0
        bad=1
    }
}
END { exit bad }
' kernel="$2:" "$dump"
