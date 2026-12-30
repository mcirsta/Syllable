if [ -n "$SWAP_DRAW" ]
then
	. "${talk%/*}/desktop.sh"
	start_server
	say '/boot/swapbench & job=$!; /boot/drawbench; wait $job; echo done$((1+1))\n'
else
	say '/boot/swapbench; echo done$((1+1))\n'
fi
expect 'done2' 150
grep -q 'swap benchmark passed' "$out" || failed="swap benchmark failed"
if [ -n "$SWAP_DRAW" ]; then
	grep -q 'draw 7 ' "$out" || failed="drawing benchmark failed"
fi
