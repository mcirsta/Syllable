# Runs inside Syllable, from the test hook (docs/milestone-1.md).
# musl_test.cmake checks the output against dynamic_test.expect.
# The loader finds the libraries of the test through LD_LIBRARY_PATH.
echo "TEST BEGIN"
. /test/loader_setup.sh
LD_LIBRARY_PATH=/test /test/dynamic
echo "exit status $?"
echo "TEST END"
