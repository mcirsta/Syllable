# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against locals_test.expect.
echo "TEST BEGIN"
/test/locals
echo "exit status $?"
ls -l /tmp
echo "TEST END"
