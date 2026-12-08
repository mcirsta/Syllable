# The web server of internet_test: QEMU runs it for each connection to
# 10.0.2.100, port 80, with the connection as standard input and output.
while read line && [ "${#line}" -gt 1 ]; do :; done
printf 'HTTP/1.1 200 OK\r\nContent-Length: 6\r\nConnection: close\r\n\r\nhello\n'
