# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against hello_test.expect.
echo "TEST BEGIN"
HELLO_TEST=yes /test/hello one two
echo "exit status $?"
echo "TEST END"
