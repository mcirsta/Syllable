# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against threads_test.expect.
echo "TEST BEGIN"
/test/threads
echo "exit status $?"
echo "TEST END"
