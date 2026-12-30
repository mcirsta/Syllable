if [ -n "$BENCHMARK" ]; then
	say '/boot/renderer 32; echo done$((1+1))\n'
else
	. "${talk%/*}/desktop.sh"
	start_server
	say '/boot/renderer; echo done$((1+1))\n'
fi
expect 'done2' 150
if [ -n "$EXPECTED_RENDERER" ]; then
	grep -q "renderer CPU .* selected $EXPECTED_RENDERER" "$out" || failed="expected $EXPECTED_RENDERER drawing"
fi
grep -q 'renderer finished' "$out" || failed="renderer test failed"
