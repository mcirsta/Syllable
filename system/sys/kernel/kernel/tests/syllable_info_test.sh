# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against syllable_info_test.expect.
echo "TEST BEGIN"
/test/syllable_info
echo "exit status $?"
echo "TEST END"
