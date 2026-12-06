# Runs inside Syllable, from the test hook (docs/milestone-1.md), in the
# shell of the released system. It starts our bash on bash_script.sh.
# musl_test.cmake checks the output against bash_test.expect.
echo "TEST BEGIN"
/test/bash /test/bash_script.sh
echo "exit status $?"
echo "TEST END"
