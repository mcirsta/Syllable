# Runs inside Syllable, from the test hook (docs/milestone-1.md).
# hello_test.cmake checks the output.
echo "TEST BEGIN"
/test/hello one two
echo "exit status $?"
echo "TEST END"
