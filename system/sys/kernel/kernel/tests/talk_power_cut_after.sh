# For image_talk.sh, power_cut_test: the system starts from the disk that
# talk_power_cut.sh left, finds what was synced before, and writes again.
say 'cat /boot/note; ls /boot/work | wc -l\n'
expect "kept23"
# the files of the three newest rounds
say 'for n in $(ls /boot/s | cut -c2- | sort -n | uniq | tail -n 3); do for k in f d; do echo "$k$n=$(cat /boot/s/$k$n)"; done; done; echo end$((1+1))\n'
expect "end2" 60
say 'rm -r /boot/work /boot/s && cp -a /bin /boot/again && sync && echo again$((1+1))\n'
expect "again2" 60
