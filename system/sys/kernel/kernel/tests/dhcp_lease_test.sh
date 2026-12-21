# dhcpc with a server that does what QEMU's never does (dhcp_server.py):
# addresses for a few seconds, renewed once and then not, a refusal, silence
# and wrong messages.
echo "TEST BEGIN"
/test/dhcp_lease
route -n
# what the server heard is in inject.out on the host; it needs a moment for
# the last message
sleep 1
echo "TEST END"
