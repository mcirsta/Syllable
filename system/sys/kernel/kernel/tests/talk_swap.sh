if [ -n "$SWAP_FAULTS" ]
then
	say '/boot/swap faults; echo finish""ed$?\n'
else
	say '/boot/swap pressure; echo finish""ed$?\n'
fi
expect "finished" 180
grep -q 'swap test passed' "$out" || failed="swap test failed"
