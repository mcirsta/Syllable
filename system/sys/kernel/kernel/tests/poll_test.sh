# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against poll_test.expect.
echo "TEST BEGIN"
/test/poll
echo "exit status $?"
echo "TEST END"
