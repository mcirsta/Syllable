say '/boot/remap; echo resized$((42+$?))\n'
expect 'resized4' 60
grep -q 'remap passed' "$out" && grep -q 'resized42' "$out" || failed="remap failed"
