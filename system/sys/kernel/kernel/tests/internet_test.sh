# Runs on our own image, as its start-up script (musl_test.cmake), with a
# network card. musl_test.cmake checks the output against
# internet_test.expect. The web server is outside the network that the
# interface is given: see internet.c.
echo "TEST BEGIN"
ifconfig eth0 10.0.2.15 netmask 255.255.255.240 up
echo "ifconfig: $?"
/test/internet interfaces
/test/internet names
cat /etc/resolv.conf
echo "no name server yet: $?"
echo "nameserver 10.0.2.15" > /run/resolv.conf
cat /etc/resolv.conf
/test/internet lookup
/test/internet silent
echo "- no route"
route -n
/test/internet web
echo "- a gateway for everything"
route add default gw 10.0.2.2
echo "route add: $?"
route -n
/test/internet web
wget -O - http://webhost/hello.txt
echo "wget: $?"
route del default
echo "route del: $?"
route -n
/test/internet web
echo "- a gateway for one network"
route add -net 10.0.2.96 netmask 255.255.255.224 gw 10.0.2.2 metric 5
echo "route add: $?"
route -n
/test/internet web
echo "TEST END"
