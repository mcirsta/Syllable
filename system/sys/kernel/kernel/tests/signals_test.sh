# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against signals_test.expect.
echo "TEST BEGIN"
/test/signals
echo "exit status $?"
echo "TEST END"
