# Runs on our own image, as its start-up script (musl_test.cmake).
# As dynamic_test.sh, with the program built position independent.
# musl_test.cmake checks the output against dynamic_test.expect.
echo "TEST BEGIN"
LD_LIBRARY_PATH=/test /test/dynamic_pie
echo "exit status $?"
echo "TEST END"
