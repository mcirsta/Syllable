# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against spawn_test.expect.
echo "TEST BEGIN"
/test/spawn
echo "exit status $?"
echo "TEST END"
