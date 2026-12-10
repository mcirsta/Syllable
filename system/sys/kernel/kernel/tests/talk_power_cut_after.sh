# For image_talk.sh, power_cut_test: the system starts from the disk that
# talk_power_cut.sh left, finds what was synced before, and writes again.
say 'cat /boot/note; ls /boot/work | wc -l\n'
expect "kept23"
say 'rm -r /boot/work && cp -a /bin /boot/again && sync && echo again$((1+1))\n'
expect "again2" 60
