# Runs on our own image, as its start-up script (musl_test.cmake), with a
# network card. musl_test.cmake checks the output against
# internet_test.expect.
echo "TEST BEGIN"
ifconfig eth0 10.0.2.15 netmask 255.255.255.0 up
echo "ifconfig: $?"
/test/internet
echo "exit status $?"
wget -O - http://webhost/hello.txt
echo "wget: $?"
echo "TEST END"
