# Runs on our own image, as its start-up script (musl_test.cmake).
echo "TEST BEGIN"
/test/hostname
echo "exit status $?"
echo "TEST END"
