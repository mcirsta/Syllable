# Runs inside Syllable, from the test hook (docs/milestone-1.md).
# musl_test.cmake checks the output against poll_test.expect.
echo "TEST BEGIN"
/test/poll
echo "exit status $?"
echo "TEST END"
