# Runs on our own image, as its start-up script (musl_test.cmake), which
# puts devfs_churn in the image's system/drivers/dev/test/.
# musl_test.cmake checks the output against devfs_test.expect.
echo "TEST BEGIN"
/test/devfs
echo "exit status $?"
echo "TEST END"
