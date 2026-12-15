# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against kill_wait_test.expect.
echo "TEST BEGIN"
/test/kill_wait
echo "exit status $?"
echo "TEST END"
