. "${talk%/*}/desktop.sh"
say '/boot/drawbench mem\n'
expect 'used KiB '
start_server
say '/boot/drawbench mem; /boot/drawbench\n'
expect 'draw 7 ' 120
say '/boot/crowd 8 12\n'
expect 'programs came and went, 0 of them badly' 140
