# For image_talk.sh, boot_disk_test: a machine whose only keyboard is a USB
# one. What is typed there reaches the shell on the screen, and a key that
# is held repeats, as with the PS/2 keyboard in talk_boot_disk.sh.
say 'echo started$((1+1))\n'
expect "started2"
keys 'echo k>/boot/usbtyped'
say 'while [ ! -f /boot/usbtyped ]; do sleep 1; done; echo typed$((1+1))\n'
expect "typed2"
press 'echo '
monitor "sendkey x 1500"
sleep 2
keys '>/boot/usbheld'
say 'while [ ! -f /boot/usbheld ]; do sleep 1; done; read held < /boot/usbheld; [ ${#held} -ge 10 ] && [ ${#held} -le 60 ] && echo repeated$((1+1))\n'
expect "repeated2"
