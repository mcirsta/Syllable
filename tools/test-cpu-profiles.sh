#!/bin/sh
# Run the two Release builds' clients against each other's installed libraries.
# The same directory layout works for a local build and a CI test bundle.
set -eu
tests=$(dirname "$(readlink -f "$0")")/../system/sys/kernel/kernel/tests
i686=$(realpath "$1")
sse2=$(realpath "$2")
check()
{
    test "$(cat "$1/cpu-profile")" = "$2"
    for program in cxx_dynamic_test/cxx cpu_state_dynamic_test/cpu_state \
                   disk_programs/renderer libsyllable_test/libsyllable jpeg_test/jpeg libs_test/libs
    do
        readelf -d "$1/$program" | grep -q 'NEEDED.*libc\.so' || {
            echo "Missing or non-dynamic $2 client: $program" >&2
            exit 1
        }
    done
}
check "$i686" i686
check "$sse2" sse2
cmp "$i686/kernel/kernel.so" "$sse2/kernel/kernel.so"
run()
{
    cmake -DBUILD="$1" -DCLIENTS="$2" -DPROFILE="$3" -DCPU_MODEL=qemu32 \
        -DWORK="$1/cpu_cross_test" -P "$tests/cpu_matrix.cmake"
}
run "$i686" "$sse2" i686 &
first=$!
result=0
run "$sse2" "$i686" sse2 || result=1
wait "$first" || result=1
exit "$result"
