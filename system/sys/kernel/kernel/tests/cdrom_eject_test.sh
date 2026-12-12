# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against cdrom_eject_test.expect.
echo "TEST BEGIN"
/test/cdrom_eject
echo "exit status $?"
echo "TEST END"
