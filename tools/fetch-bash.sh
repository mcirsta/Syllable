#!/bin/sh
# Fetches bash 5.3 and its official patches from the GNU server, checks them
# against tools/bash-5.3.sha256, and leaves the patched source in DIR/bash-5.3.
# Give that directory to the kernel build as -DSYLLABLE_BASH_SOURCE.
#
# usage: fetch-bash.sh DIR
set -e
[ $# -eq 1 ] || { echo "usage: $0 DIR" >&2; exit 2; }
sums=$(cd "$(dirname "$0")" && pwd)/bash-5.3.sha256
url=https://ftp.gnu.org/gnu/bash
mkdir -p "$1/dl"
cd "$1/dl"
while read -r sum file; do
    [ -f "$file" ] && continue
    case $file in
        *.tar.gz) curl -sSfO "$url/$file" ;;
        *) curl -sSfO "$url/bash-5.3-patches/$file" ;;
    esac
done < "$sums"
sha256sum -c --quiet "$sums"
cd ..
rm -rf bash-5.3
tar xzf dl/bash-5.3.tar.gz
cd bash-5.3
for patch in ../dl/bash53-*; do
    patch -p0 -s < "$patch"
done
echo "bash source: $(pwd)"
