# The web server of internet_test and network_test: QEMU runs it for each
# connection to 10.0.2.100, port 80, with the connection as standard input
# and output. With an argument it greets that. /large is 4 MB of zeros.
read -r method path version
while read line && [ "${#line}" -gt 1 ]; do :; done
if [ "$path" = /large ]
then
	printf 'HTTP/1.1 200 OK\r\nContent-Length: 4194304\r\nConnection: close\r\n\r\n'
	exec head -c 4194304 /dev/zero
fi
text="hello${1:+ $1}"
printf 'HTTP/1.1 200 OK\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s\n' $((${#text} + 1)) "$text"
