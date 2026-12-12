# For image_talk.sh, mouse_test: the system that Limine started from the
# disk, with /mouse on its root, which is /boot here. MOUSE (ps2 or usb)
# says which mouse the program reads. While the program waits, before it
# reads, QEMU's monitor moves that mouse 30 to the right and 20 down, in a
# few steps, and clicks: the driver keeps all of it. QEMU's PS/2 mouse
# holds only 16 bytes, five packets, until the guest takes them, so the
# commands come a little apart.
say 'echo up$((1+1))\n'
expect "up2"
say "/boot/mouse $MOUSE\\n"
expect "ready"
for command in 'mouse_move 10 0' 'mouse_move 10 0' 'mouse_move 10 0' 'mouse_move 0 20' 'mouse_button 1' 'mouse_button 0'
do
	monitor "$command"
	sleep 0.2
done
expect "x 30 y 20 buttons 1"
expect "x 30 y 20 buttons 0"
