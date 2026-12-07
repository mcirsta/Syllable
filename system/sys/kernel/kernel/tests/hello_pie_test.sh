# Runs inside Syllable, from the test hook (docs/milestone-1.md).
# hello.c built as a static position-independent program.
# musl_test.cmake checks the output against hello_pie_test.expect.
echo "TEST BEGIN"
HELLO_TEST=yes /test/hello_pie one two
echo "exit status $?"
echo "TEST END"
