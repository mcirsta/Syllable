# Runs on our own image, as its start-up script (musl_test.cmake), with
# two network cards on one QEMU hub, so that what one sends the other gets.
echo "TEST BEGIN"
# an address for each card, once its driver has it
for card in eth0:10.0.8.1 eth1:10.0.9.1
do
	n=0
	while ! ifconfig ${card%:*} inet ${card#*:} netmask 255.255.255.0 up > /dev/null 2>&1 && [ $n -lt 30 ]
	do
		sleep 1
		n=$((n + 1))
	done
done
/test/udp_cards
echo "exit status $?"
echo "TEST END"
