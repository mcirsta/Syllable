# Runs on our own image, as its start-up script (musl_test.cmake), in the
# bash of the image. It starts the bash under test on bash_script.sh.
# musl_test.cmake checks the output against bash_test.expect.
echo "TEST BEGIN"
/test/bash /test/bash_script.sh
echo "exit status $?"
echo "TEST END"
