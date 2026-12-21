# Runs on our own image, as its start-up script (musl_test.cmake), with a
# network card: SIOCDELRT deletes a route only with the gateway it is given.
echo "TEST BEGIN"
n=0
while ! ifconfig eth0 inet 10.0.2.15 netmask 255.255.255.0 up > /dev/null 2>&1 && [ $n -lt 30 ]
do
	sleep 1
	n=$((n + 1))
done
count()
{
	echo "routes to 10.5.0.0: $(route -n | grep -c '^10\.5\.0\.0 ')"
}
/test/routes add 10.5.0.0 255.255.0.0 10.0.2.2
/test/routes del 10.5.0.0 255.255.0.0 10.0.2.9
count
/test/routes del 10.5.0.0 255.255.0.0 10.0.2.2
count
/test/routes add 10.5.0.0 255.255.0.0 10.0.2.2
/test/routes del 10.5.0.0 255.255.0.0 0.0.0.0
count
echo "TEST END"
