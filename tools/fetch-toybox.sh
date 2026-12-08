#!/bin/sh
# Fetches toybox 0.8.15 from the project's server, checks it against
# tools/toybox-0.8.15.sha256, and leaves the source in DIR/toybox-0.8.15.
# Give that directory to the kernel build as -DSYLLABLE_TOYBOX_SOURCE.
# The project publishes no checksums: ours is of the file as we first
# fetched it.
#
# usage: fetch-toybox.sh DIR
set -e
[ $# -eq 1 ] || { echo "usage: $0 DIR" >&2; exit 2; }
sums=$(cd "$(dirname "$0")" && pwd)/toybox-0.8.15.sha256
url=https://landley.net/toybox/downloads
mkdir -p "$1/dl"
cd "$1/dl"
[ -f toybox-0.8.15.tar.gz ] || curl -sSfO "$url/toybox-0.8.15.tar.gz"
sha256sum -c --quiet "$sums"
cd ..
rm -rf toybox-0.8.15
tar xzf dl/toybox-0.8.15.tar.gz
echo "toybox source: $(pwd)/toybox-0.8.15"
