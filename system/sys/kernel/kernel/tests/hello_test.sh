# Runs inside Syllable, from the test hook (docs/milestone-1.md).
# musl_test.cmake checks the output against hello_test.expect.
echo "TEST BEGIN"
HELLO_TEST=yes /test/hello one two
echo "exit status $?"
echo "TEST END"
