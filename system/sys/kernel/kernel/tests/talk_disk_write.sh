# For image_talk.sh, own_disk_test: the system is on a disk, and what is
# written there must still be there after it was turned off.
say 'mkdir /boot/home/test && cd /boot/home/test && echo kept$((20+3)) > note && ln -s note link && chmod 640 note && touch -d @1000000 note && echo written$((1+1)); cd /\n'
expect "written2"
# a place of the system itself, through the link that init made
say 'echo edited$((2+2)) >> /etc/motd && rm /bin/hello && sync && echo synced$((1+1))\n'
expect "synced2"
# attributes, through Linux's calls for extended attributes: a small one, one
# too large for the inode, one that is removed, one of the link itself
say 'cd /boot/home/test && setfattr -n user.author -v Marius note && setfattr -n user.big -v "$(printf %%2000s x)" note && setfattr -n user.gone -v 1 note && setfattr -x user.gone note && setfattr -h -n user.of_link -v 1 link && echo attrs$((1+1)); cd /\n'
expect "attrs2"
say 'setfattr -n trusted.other -v 1 /boot/home/test/note || echo refused$((1+1))\n'
expect "refused2"
# attributes with a type, through Syllable's own calls. Linux's calls keep
# the type: four bytes go into an int32, three do not
say 'cd /boot/home/test && attr note rating int32 5 && attr note when int64 1000000000000 && attr note title string Hello && setfattr -n user.rating -v 1234 note && echo typed$((1+1)); setfattr -n user.rating -v 123 note || echo fits$((0))not; attr note | grep rating\n'
expect "typed2"
expect "fits0not"
expect "rating int32 4 875770417"
# an attribute that is too large for the inode gets another type
say 'attr note large raw "$(printf %%2000s x)" && attr note large int32 7 && attr note | grep large; cd /; sync\n'
expect "large int32 4 7"
# A file's name is kept in its inode: the new one after a rename into another
# directory, and a long one in an inode that attributes have filled, of which
# one then moves to the directory of attributes. fsck.afs
# compares each with the directory afterwards.
say 'cd /boot/home/test && echo x > first && mkdir sub && mv first sub/second && echo y > full && attr full pad raw "$(printf %%700s x)" && mv full $(printf %%0200d 7) && echo pad$(getfattr -n user.pad --only-values $(printf %%0200d 7) | wc -c) && mv sub sub2 && getfattr -d sub2/second | grep -c . ; echo named$((1+1)); cd /; sync\n'
expect "pad700"
expect "named2"
# Indexes and a query. An index holds the values written after it was made,
# so the rating that note got above is in none. The files are found through
# an index, with && and ||, by whole numbers of both sizes, doubles and
# strings, and their paths come from the names in the inodes.
say 'cd /boot && index create /boot rating int32 && index create /boot title string && index create /boot price double && index create /boot gone int32 && index rm /boot gone && mkdir -p q/deep && for i in 1 2 3 4 5 6 7 8 9; do echo $i > q/deep/f$i; attr q/deep/f$i rating int32 $((i%%3)); attr q/deep/f$i title string name$i; attr q/deep/f$i size int64 $i; attr q/deep/f$i price double $((i-5)).5; done; index ls /boot | sort | tr "\\n" " "; echo end; cd /\n'
expect "price double rating int32 title string end" 60
say 'query /boot "rating == 0" | sort | tr "\\n" " "; echo end\n'
expect "/boot/q/deep/f3 /boot/q/deep/f6 /boot/q/deep/f9 end"
say 'query /boot "rating <= 0 && size >= 6" | sort | tr "\\n" " "; echo end\n'
expect "/boot/q/deep/f6 /boot/q/deep/f9 end"
say 'query /boot/bin "title == name4 || rating == 2 && title != name5 || title >= name8" | sort | tr "\\n" " "; echo end\n'
expect "/boot/q/deep/f2 /boot/q/deep/f4 /boot/q/deep/f8 /boot/q/deep/f9 end"
say 'query /boot "price < -2" | sort | tr "\\n" " "; echo end; query /boot "price > 2.75 && price <= 4.5" | sort | tr "\\n" " "; echo end\n'
expect "/boot/q/deep/f1 /boot/q/deep/f2 /boot/q/deep/f3 end"
expect "/boot/q/deep/f8 /boot/q/deep/f9 end"
say 'echo none: $(query /boot "rating > 100") end; query /boot "size == 3" || echo noindex$((1+1))\n'
expect "none: end"
expect "noindex2"
# more files than one walk of the index takes, with paths that do not fit
# in one call
say 'd=/boot/q/$(printf %%0200d 1); mkdir $d && for i in 0 1 2 3; do for j in 0 1 2 3 4 5 6 7 8 9; do echo > $d/t$i$j; attr $d/t$i$j rating int32 50; done; done; echo count$(query /boot "rating == 50" | sort -u | wc -l)\n'
expect "count40" 60
# a file that is moved, one in a directory that is renamed, one that is
# removed and one whose value changes
say 'cd /boot/q && mv deep/f3 moved && mv deep deep2 && rm deep2/f6 && attr deep2/f9 rating int32 1 && query /boot "rating == 0" | tr "\\n" " "; echo end; cd /; sync\n'
expect "/boot/q/moved end"
# an index of floats, and one of more files than a node of its tree holds
say 'cd /boot && index create /boot weight float && index create /boot n int32 && for i in 1 2 3 4 5; do echo > q/w$i; attr q/w$i weight float $i.25; done; query /boot "weight > 2.5 && weight <= 4.25" | sort | tr "\\n" " "; echo end; cd /\n'
expect "/boot/q/w3 /boot/q/w4 end" 30
say 'mkdir /boot/big; for i in 0 1 2 3 4 5; do for j in 0 1 2 3 4 5 6 7 8 9; do for k in 0 1 2 3 4 5 6 7 8 9; do echo > /boot/big/$i$j$k; attr /boot/big/$i$j$k n int32 $((i+j+k)); done; done; done; echo count$(query /boot "n >= 20" | wc -l) all$(query /boot "n >= 0" | sort -u | wc -l); sync\n'
expect "count20 all600" 240
