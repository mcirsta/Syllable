# Runs inside Syllable, from the test hook (docs/milestone-1.md).
# musl_test.cmake checks the output against dynamic_test.expect.
# The program asks for musl's loader, which is musl's libc.so, as
# /test/libc.so; the loader finds the other libraries through
# LD_LIBRARY_PATH.
echo "TEST BEGIN"
LD_LIBRARY_PATH=/test /test/dynamic
echo "exit status $?"
echo "TEST END"
