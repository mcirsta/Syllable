#!/bin/sh
# Runs all tests at once, again and again, and keeps the files of every test
# that failed: faults that depend on timing show only under load, and the
# next run overwrites the logs.
#
#   repeat-tests.sh [-b BUILD] [-j JOBS] RUNS [KEEP]
#
# BUILD is the build tree (~/build-kernel), KEEP the directory for what
# failed (BUILD/failed, emptied first). Exit status 1 if any test failed.
build=$HOME/build-kernel
jobs=8
while getopts b:j: option
do
	case $option in
	b) build=$OPTARG ;;
	j) jobs=$OPTARG ;;
	*) exit 2 ;;
	esac
done
shift $((OPTIND - 1))
runs=${1:?usage: repeat-tests.sh [-b BUILD] [-j JOBS] RUNS [KEEP]}
keep=${2:-$build/failed}

cd "$build" || exit 2
rm -rf "$keep"
mkdir -p "$keep" || exit 2
status=0
run=1
while [ $run -le "$runs" ]
do
	ctest -j "$jobs" > "$keep/ctest_$run.log" 2>&1
	for test in $(sed -n 's/.*Test *#[0-9]*: \([a-z_0-9]*\) .*\*\*\*.*/\1/p' "$keep/ctest_$run.log")
	do
		status=1
		echo "run $run: $test failed"
		[ -d "$test" ] && cp -r "$test" "$keep/${test}_$run"
		[ -f "$test.log" ] && cp "$test.log" "$keep/${test}_$run.log"
	done
	echo "run $run: $(grep 'tests passed' "$keep/ctest_$run.log")"
	run=$((run + 1))
done
exit $status
