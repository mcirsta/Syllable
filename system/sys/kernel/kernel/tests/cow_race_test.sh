# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against cow_race_test.expect.
echo "TEST BEGIN"
/test/cow_race 10
echo "exit status $?"
echo "TEST END"
