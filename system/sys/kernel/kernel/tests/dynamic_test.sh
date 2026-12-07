# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against dynamic_test.expect.
# The loader finds the libraries of the test through LD_LIBRARY_PATH.
echo "TEST BEGIN"
LD_LIBRARY_PATH=/test /test/dynamic
echo "exit status $?"
echo "TEST END"
