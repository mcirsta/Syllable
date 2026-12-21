# Runs on our own image, as its start-up script (musl_test.cmake).
echo "TEST BEGIN"
/test/file_locks
echo "exit status $?"
echo "TEST END"
