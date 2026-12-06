echo "TEST BEGIN"
# Runs inside Syllable, from the test hook (docs/milestone-1.md).
# musl_test.cmake checks the output against files_test.expect.
# The program reads the first line of this file.
/test/files
echo "exit status $?"
echo "TEST END"
