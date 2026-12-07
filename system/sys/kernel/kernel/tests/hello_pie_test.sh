# Runs on our own image, as its start-up script (musl_test.cmake).
# hello.c built as a static position-independent program.
# musl_test.cmake checks the output against hello_pie_test.expect.
echo "TEST BEGIN"
HELLO_TEST=yes /test/hello_pie one two
echo "exit status $?"
echo "TEST END"
