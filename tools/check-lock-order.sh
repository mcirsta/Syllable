#!/bin/sh
# Builds the kernel with the lock order checker (kernel/lockorder.c) in a
# tree of its own, with the settings of the usual build tree, and runs all
# tests there. A test fails when the checker reports locks that are taken
# in two orders.
#
#   check-lock-order.sh [-b BUILD] [-o TREE] [-j JOBS]
#
# BUILD is the usual build tree (~/build-kernel), TREE the one for the
# checker (~/build-lockorder). Exit status as ctest gives it.
build=$HOME/build-kernel
tree=$HOME/build-lockorder
jobs=8
while getopts b:o:j: option
do
	case $option in
	b) build=$OPTARG ;;
	o) tree=$OPTARG ;;
	j) jobs=$OPTARG ;;
	*) exit 2 ;;
	esac
done

cache=$build/CMakeCache.txt
[ -f "$cache" ] || { echo "no build tree in $build" >&2; exit 2; }
source=$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "$cache")

# the settings that were given to the usual tree: -DNAME=VALUE for each
set --
for name in $(sed -n 's/^\(MUSL_[A-Z_]*\|SYLLABLE_[A-Z_]*\|CMAKE_BUILD_TYPE\):.*/\1/p' "$cache")
do
	[ "$name" = SYLLABLE_LOCK_ORDER ] && continue
	set -- "$@" "-D$name=$(sed -n "s/^$name:[A-Z]*=//p" "$cache")"
done

cmake -S "$source" -B "$tree" -G Ninja "$@" -DSYLLABLE_LOCK_ORDER=ON > "$tree.cmake.log" 2>&1 ||
	{ echo "cmake failed, see $tree.cmake.log" >&2; exit 2; }
cmake --build "$tree" > "$tree/ninja.log" 2>&1 ||
	{ echo "the build failed, see $tree/ninja.log" >&2; exit 2; }
ctest --test-dir "$tree" -j "$jobs" --output-on-failure > "$tree/ctest.out" 2>&1
status=$?
grep "tests passed\|\*\*\*" "$tree/ctest.out"
grep -a -l "Lock order:" "$tree"/*.log "$tree"/*/kernel.log 2> /dev/null | sed 's/^/report in /'
exit $status
