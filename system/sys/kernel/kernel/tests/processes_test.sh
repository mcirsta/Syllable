# Runs on our own image, as its start-up script.
# musl_test.cmake checks the output against processes_test.expect.
echo "TEST BEGIN"
/test/processes
echo "exit status $?"
echo "TEST END"
