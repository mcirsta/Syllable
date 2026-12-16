# Runs on our own image, as its start-up script (musl_test.cmake), with a
# network card and QEMU's DHCP server. dhcpc gives the card its address and
# writes the gateway and the name server; dhcp_test.expect is what must come
# out. The web server is the one of internet_test.
echo "TEST BEGIN"
cat /etc/resolv.conf
echo "no name server yet: $?"
/sbin/dhcpc -d eth0
echo "dhcpc: $?"
# dhcpc stays to renew the lease: wait for the name server it writes last
n=0
while ! grep -q nameserver /etc/resolv.conf 2> /dev/null && [ $n -lt 30 ]
do
	sleep 1
	n=$((n + 1))
done
cat /etc/resolv.conf
route -n
wget -O - http://webhost/hello.txt
echo "wget: $?"
# more than fits into the receive buffer: the sender must hear of each piece
# of it that is free again (tcp_recvmsg() in kernel/net/tcp.c), or it waits
# for its own timer, 5 seconds each time
wget -O - http://webhost/large | wc -c
echo "TEST END"
