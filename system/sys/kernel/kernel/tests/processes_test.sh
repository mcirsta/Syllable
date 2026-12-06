# Runs inside Syllable, from the test hook (docs/milestone-1.md).
# musl_test.cmake checks the output against processes_test.expect.
echo "TEST BEGIN"
/test/processes
echo "exit status $?"
echo "TEST END"
