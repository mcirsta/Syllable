# Manual only. Compare the same portable API in both link configurations.
say 'export LD_LIBRARY_PATH=/boot; /boot/playcheck; echo shared$((42+$?))\n'
expect 'playback passed' 40
expect 'shared42'
say '/boot/playfast; echo native$((42+$?))\n'
expect 'playback passed' 40
expect 'native42'
say '/boot/playcheck pair; echo clients$((42+$?))\n'
expect 'clients42' 40
if [ "$PLAYBACK_MODE" = bench ]; then
	say '/boot/playcheck bench; echo shared$((42+$?))\n'
	expect 'playback passed' 180
	expect 'shared42'
	say '/boot/playfast bench; echo native$((42+$?))\n'
	expect 'playback passed' 180
	expect 'native42'
fi
