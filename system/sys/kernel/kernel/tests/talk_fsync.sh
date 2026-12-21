# For image_talk.sh, fsync_test: the program (fsync.c) is /fsync on the root
# of the system, a disk, which is /boot here.

say 'echo up$((1+1))\n'
expect "up2"
say '/boot/fsync\n'
expect "made: 0 failed" 60
expect "changed: 0 failed" 120
say 'echo after$((1+1))\n'
expect "after2"
