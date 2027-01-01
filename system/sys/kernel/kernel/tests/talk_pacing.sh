# Off-image only. Use a disposable guest.
. "$(dirname "$talk")/desktop.sh"
start_server
say '/boot/mixcheck --device && /boot/pacecheck; echo paceend$((42+$?))\n'
expect 'paceend42' 600
say '/boot/mixcheck --events && /boot/mixcheck --events-timed; echo events$((42+$?))\n'
expect 'events42' 45
say '/boot/playercheck --transitions; echo transitions$((42+$?))\n'
expect 'transitions42' 90
say '/boot/playercheck --recover; echo recover$((42+$?))\n'
expect 'recover42' 90
