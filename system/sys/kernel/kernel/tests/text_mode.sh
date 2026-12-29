#!/bin/sh
# text_mode.sh DISK: has the disk that tools/make-disk.sh made start without
# the desktop, with a shell on the screen: for the tests that use that shell
# or start an application server of their own.
set -e
export MTOOLS_SKIP_CHECK=1
boot=$1@@1M
mcopy -o -i "$boot" ::/limine.conf "$1.conf"
sed -i "s/^ *cmdline: .*/&${2:+ $2} bootmode=text/" "$1.conf"
grep -q 'bootmode=text$' "$1.conf"
mcopy -o -i "$boot" "$1.conf" ::/limine.conf
rm "$1.conf"
