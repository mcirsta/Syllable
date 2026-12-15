# Runs on our own image, as its start-up script (musl_test.cmake), with the
# FAT disk of make_fat_names.sh as the second IDE channel's second disk.
# musl_test.cmake checks the output against force_unmount_test.expect.
echo "TEST BEGIN"
/test/force_unmount
echo "exit status $?"
echo "TEST END"
