# Runs on our own image, as its start-up script (musl_test.cmake), with a
# network card whose ARP requests arp_answer.py answers.
echo "TEST BEGIN"
ifconfig eth0 10.0.3.15 netmask 255.255.255.0 up
echo "ifconfig: $?"
/test/arp_expire
echo "exit status $?"
echo "TEST END"
