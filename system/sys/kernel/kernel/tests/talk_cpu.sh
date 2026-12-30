# Boot the real desktop once per CPU and run all the clients in that session.
. "${talk%/*}/desktop.sh"
again appserver
again dlogin
asks login
keys "syllable"
again registrar
again Dock
desktop session
say '/boot/desk snapshot; sh /boot/cpu-check; echo cpu-check-$((42+$?))\n'
expect 'cpu-check-42' 90
