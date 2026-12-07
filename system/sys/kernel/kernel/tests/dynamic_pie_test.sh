# Runs inside Syllable, from the test hook (docs/milestone-1.md).
# As dynamic_test.sh, with the program built position independent.
# musl_test.cmake checks the output against dynamic_test.expect.
echo "TEST BEGIN"
. /test/loader_setup.sh
LD_LIBRARY_PATH=/test /test/dynamic_pie
echo "exit status $?"
echo "TEST END"
