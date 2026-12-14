# Runs on our own image, as its start-up script (net_input_test.cmake),
# with a network card that net_input.py sends frames to. The card gets an
# address; then the first datagram to UDP port 7000 is printed.
echo "TEST BEGIN"
ifconfig eth0 10.0.3.15 netmask 255.255.255.0 up
echo "ifconfig: $?"
nc -u -l -p 7000 | head -n 1
echo "TEST END"
