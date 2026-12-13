# Runs on our own image, as its start-up script (musl_test.cmake), which
# puts driver_load_slow in the image's system/drivers/dev/test/.
# musl_test.cmake checks the output against driver_load_test.expect.
echo "TEST BEGIN"
/test/driver_load
echo "exit status $?"
echo "TEST END"
