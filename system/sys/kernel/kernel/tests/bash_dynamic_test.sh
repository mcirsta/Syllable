# Runs inside Syllable, from the test hook (docs/milestone-1.md), in the
# shell of the released system. As bash_test.sh, with the bash that is
# linked with libc.so. musl_test.cmake checks the output against
# bash_test.expect.
echo "TEST BEGIN"
. /test/loader_setup.sh
/test/bash /test/bash_script.sh
echo "exit status $?"
echo "TEST END"
