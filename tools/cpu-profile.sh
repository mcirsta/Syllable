# Sourced by build-musl.sh and build-gcc.sh. Keep the 32-bit ABI in both
# profiles. GCC's x86-64 architecture in 32-bit mode is our original SSE2
# target. Only the download cache is shared.
if [ "$#" -ne 2 ] || [ -z "$1" ]; then
    echo "usage: $0 DIR i686|sse2" >&2
    exit 2
fi
cpu=$2
case "$cpu" in
    i686) arch=i686 ;;
    sse2) arch=x86-64 ;;
    *) echo "$0: unknown CPU profile: $cpu (use i686 or sse2)" >&2; exit 2 ;;
esac
mkdir -p "$1/$cpu"
cd "$1/$cpu"
dir=$(pwd)
