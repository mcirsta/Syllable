# Runs inside Syllable, from the test hook (docs/milestone-1.md).
# musl_test.cmake checks the output against signals_test.expect.
echo "TEST BEGIN"
/test/signals
echo "exit status $?"
echo "TEST END"
