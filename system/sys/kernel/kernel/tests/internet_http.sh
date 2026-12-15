# The web server of internet_test and network_test: QEMU runs it for each
# connection to 10.0.2.100, port 80, with the connection as standard input
# and output. With an argument it greets that.
while read line && [ "${#line}" -gt 1 ]; do :; done
text="hello${1:+ $1}"
printf 'HTTP/1.1 200 OK\r\nContent-Length: %d\r\nConnection: close\r\n\r\n%s\n' $((${#text} + 1)) "$text"
