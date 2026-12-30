say '/boot/cpubench; echo bench$((1+1))\n'
expect 'bench2' 150
grep -q 'cpu 7 ' "$out" || failed="CPU benchmark failed"
