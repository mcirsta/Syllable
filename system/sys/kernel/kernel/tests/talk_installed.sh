# For image_talk.sh, install_test: the disk the install library made,
# started alone. The file with the typed attribute and the index came along.
say 'echo started$((1+1))\n'
expect "started2"
say 'attr /boot/marked | grep level\n'
expect "int32"
say 'index ls /boot | grep -q level && echo indexed$((1+1)); echo kept > /boot/note && sync && echo done$((1+1))\n'
expect "indexed2"
expect "done2"
