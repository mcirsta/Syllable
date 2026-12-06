# Runs inside Syllable, from the test hook (docs/milestone-1.md). Gives each
# network card in turn an address and pings QEMU's gateway through it.
# network_test.cmake checks the output.
echo "TEST BEGIN"
for i in 0 1 2 3 4
do
	ifconfig eth$i down
done
for i in 0 1 2 3 4
do
	ifconfig eth$i inet 10.0.2.15 netmask 255.255.255.0 up
	ifconfig eth$i | grep Hardware
	# this ping has no working count argument: stop it after 5 seconds
	ping 10.0.2.2 &
	sleep 5
	kill $!
	ifconfig eth$i down
done
echo "TEST END"
