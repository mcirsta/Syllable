say '/boot/fbbench; echo done$((1+1))\n'
expect 'done2' 150
grep -q 'fbbench passed' "$out" || failed="framebuffer benchmark failed"
