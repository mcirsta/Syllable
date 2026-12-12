# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against thread_names_test.expect.
echo "TEST BEGIN"
/test/thread_names
echo "exit status $?"
echo "TEST END"
