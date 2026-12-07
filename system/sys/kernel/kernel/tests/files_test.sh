echo "TEST BEGIN"
# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against files_test.expect.
# The program reads the first line of this file.
/test/files
echo "exit status $?"
echo "TEST END"
