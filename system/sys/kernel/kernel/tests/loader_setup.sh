# Puts musl's loader, which is its libc.so, where programs ask for it:
# /lib/ld-musl-i386.so.1. The root directory of Syllable holds only
# directories and links, so /lib is a link into the disk, as /etc is.
# Sourced by the test scripts that run dynamically linked programs.
mkdir -p /boot/lib
cp /test/libc.so /boot/lib/ld-musl-i386.so.1
ln -s /boot/lib /lib
