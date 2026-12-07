# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against memory_test.expect.
echo "TEST BEGIN"
/test/memory
echo "exit status $?"
echo "TEST END"
