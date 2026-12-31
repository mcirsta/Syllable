# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against tcp_close_test.expect.
echo "TEST BEGIN"
/test/tcp_close
echo "exit status $?"
echo "TEST END"
