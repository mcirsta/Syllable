# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against cpu_time_test.expect.
echo "TEST BEGIN"
/test/cpu_time
echo "exit status $?"
echo "TEST END"
