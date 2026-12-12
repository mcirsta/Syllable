#!/bin/sh
# Fetches the time-zone database 2026f from IANA, checks it against
# tools/tzdata-2026f.sha256, and leaves its files in DIR/tzdata2026f. Give
# that directory to the kernel build as -DSYLLABLE_TZDATA_SOURCE, which
# compiles the zones with the build host's zic for /usr/share/zoneinfo.
# The sum is of the file as first fetched (2026-12-13), which had a good
# signature from Paul Eggert's key 7E3792A9D8ACF7D633BC1588ED97E90E62AA7E34
# (the key server's copy of the key showed it as expired).
#
# usage: fetch-tzdata.sh DIR
set -e
[ $# -eq 1 ] || { echo "usage: $0 DIR" >&2; exit 2; }
sums=$(cd "$(dirname "$0")" && pwd)/tzdata-2026f.sha256
url=https://data.iana.org/time-zones/releases
mkdir -p "$1/dl"
cd "$1/dl"
[ -f tzdata2026f.tar.gz ] || curl -sSfO "$url/tzdata2026f.tar.gz"
sha256sum -c --quiet "$sums"
cd ..
rm -rf tzdata2026f
mkdir tzdata2026f
tar xzf dl/tzdata2026f.tar.gz -C tzdata2026f
echo "time-zone database: $(pwd)/tzdata2026f"
