# For image_talk.sh, own_disk_test: the system is on a disk, and what is
# written there must still be there after it was turned off.
say 'mkdir /boot/home && cd /boot/home && echo kept$((20+3)) > note && ln -s note link && chmod 640 note && touch -d @1000000 note && echo written$((1+1)); cd /\n'
expect "written2"
# a place of the system itself, through the link that init made
say 'echo edited$((2+2)) >> /etc/motd && rm /bin/hello && sync && echo synced$((1+1))\n'
expect "synced2"
