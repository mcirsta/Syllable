# For image_talk.sh, own_disk_test: the second start of the system on the
# disk finds what the first wrote (talk_disk_write.sh).
say 'cd /boot/home && cat note && readlink link && stat -c "mode %%a time %%Y" note; cd /\n'
expect "kept23"
expect "note"
expect "mode 640 time 1000000"
say 'tail -n 1 /etc/motd; [ ! -e /bin/hello ] && echo gone$((1+1))\n'
expect "edited4"
expect "gone2"
