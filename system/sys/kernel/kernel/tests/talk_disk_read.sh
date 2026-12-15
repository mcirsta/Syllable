# For image_talk.sh, own_disk_test: the second start of the system on the
# disk finds what the first wrote (talk_disk_write.sh).
say 'cd /boot/home/test && cat note && readlink link && stat -c "mode %%a time %%Y" note; cd /\n'
expect "kept23"
expect "note"
expect "mode 640 time 1000000"
say 'tail -n 1 /etc/motd; [ ! -e /bin/hello ] && echo gone$((1+1))\n'
expect "edited4"
expect "gone2"
# the attributes are there too
say 'cd /boot/home/test && getfattr -d note | grep -v big; echo len$(getfattr -n user.big --only-values note | wc -c); getfattr -h -d link; cd /\n'
expect 'user.author="Marius"'
expect "len2000"
expect 'user.of_link="1"'
say 'getfattr -d /boot/home/test/note | grep -c gone; echo count$?\n'
expect "count1"
say 'attr /boot/home/test/note | grep -v big | sort\n'
expect "author raw 6"
expect "large int32 4 7"
expect "rating int32 4 875770417"
expect "title string 5 Hello"
expect "when int64 8 1000000000000"
# and so are the indexes, with what they hold
say 'index ls /boot | sort | tr "\\n" " "; echo end; query /boot "rating == 1" | sort | tr "\\n" " "; echo end\n'
expect "n int32 price double rating int32 title string weight float end"
expect "/boot/q/deep2/f1 /boot/q/deep2/f4 /boot/q/deep2/f7 /boot/q/deep2/f9 end"
# the large index is all there, and goes with the blocks it took
say 'echo all$(query /boot "n >= 0" | sort -u | wc -l); index rm /boot n && rm -r /boot/big; index ls /boot | sort | tr "\\n" " "; echo end; query /boot "n >= 0" || echo noindex$((1+1)); sync\n'
expect "all600" 60
expect "price double rating int32 title string weight float end" 60
expect "noindex2"
