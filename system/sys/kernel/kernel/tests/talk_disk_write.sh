# For image_talk.sh, own_disk_test: the system is on a disk, and what is
# written there must still be there after it was turned off.
say 'mkdir /boot/home && cd /boot/home && echo kept$((20+3)) > note && ln -s note link && chmod 640 note && touch -d @1000000 note && echo written$((1+1)); cd /\n'
expect "written2"
# a place of the system itself, through the link that init made
say 'echo edited$((2+2)) >> /etc/motd && rm /bin/hello && sync && echo synced$((1+1))\n'
expect "synced2"
# attributes, through Linux's calls for extended attributes: a small one, one
# too large for the inode, one that is removed, one of the link itself
say 'cd /boot/home && setfattr -n user.author -v Marius note && setfattr -n user.big -v "$(printf %%2000s x)" note && setfattr -n user.gone -v 1 note && setfattr -x user.gone note && setfattr -h -n user.of_link -v 1 link && echo attrs$((1+1)); cd /\n'
expect "attrs2"
say 'setfattr -n trusted.other -v 1 /boot/home/note || echo refused$((1+1))\n'
expect "refused2"
# attributes with a type, through Syllable's own calls. Linux's calls keep
# the type: four bytes go into an int32, three do not
say 'cd /boot/home && attr note rating int32 5 && attr note when int64 1000000000000 && attr note title string Hello && setfattr -n user.rating -v 1234 note && echo typed$((1+1)); setfattr -n user.rating -v 123 note || echo fits$((0))not; attr note | grep rating\n'
expect "typed2"
expect "fits0not"
expect "rating int32 4 875770417"
# an attribute that is too large for the inode gets another type
say 'attr note large raw "$(printf %%2000s x)" && attr note large int32 7 && attr note | grep large; cd /; sync\n'
expect "large int32 4 7"
# A file's name is kept in its inode: the new one after a rename into another
# directory, and none when attributes leave no room for a long one. fsck.afs
# compares each with the directory afterwards.
say 'cd /boot/home && echo x > first && mkdir sub && mv first sub/second && echo y > full && attr full pad raw "$(printf %%700s x)" && mv full $(printf %%0200d 7) && mv sub sub2 && getfattr -d sub2/second | grep -c . ; echo named$((1+1)); cd /; sync\n'
expect "named2"
