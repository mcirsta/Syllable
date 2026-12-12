echo "TEST BEGIN"
# Runs on our own image, as its start-up script (musl_test.cmake).
# musl_test.cmake checks the output against files_test.expect.
# The program reads the first line of this file.
/test/files
echo "exit status $?"
# /proc/self/exe of a program started by its full path and by a relative one
/test/files proc
cd /test && ./files proc
# and of one that renames its file
cp /test/files /tmp/prog && /tmp/prog proc
echo "TEST END"
