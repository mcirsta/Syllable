. "${talk%/*}/desktop.sh"
start_server
say '/boot/simdbench; echo bench$((1+1))\n'
expect 'bench2' 150
grep -q 'simd 7 ' "$out" || failed="SIMD benchmark failed"
