# Runs on our own image, as its start-up script (musl_test.cmake), with an
# empty floppy, which the BIOS disk driver has.
echo "TEST BEGIN"
/test/bios_writev
echo "exit status $?"
echo "TEST END"
