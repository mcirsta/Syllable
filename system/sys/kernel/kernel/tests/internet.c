/* The network through a card, on our own image: internet_test.sh has set
 * the interface up with ifconfig before this runs. QEMU gives the guest
 * the address 10.0.2.15, a name server at 10.0.2.3 and, for this test, a
 * web server at 10.0.2.100 (internet_http.sh), which /etc/hosts calls
 * webhost.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

static void interfaces( void )
{
	struct ifreq asList[8];
	struct ifreq sRequest;
	struct ifconf sConf;
	int nSocket = socket( AF_INET, SOCK_DGRAM, 0 );
	int nResult;
	int i;

	sConf.ifc_len = sizeof( asList );
	sConf.ifc_req = asList;
	nResult = ioctl( nSocket, SIOCGIFCONF, &sConf );
	printf( "list of interfaces: %d:", nResult );
	for ( i = 0; nResult == 0 && i < sConf.ifc_len / ( int )sizeof( asList[0] ); ++i )
	{
		printf( " %s", asList[i].ifr_name );
	}
	printf( "\n" );

	memset( &sRequest, 0, sizeof( sRequest ) );
	strcpy( sRequest.ifr_name, "eth0" );
	nResult = ioctl( nSocket, SIOCGIFADDR, &sRequest );
	printf( "address: %d %s\n", nResult, inet_ntoa( ( ( struct sockaddr_in * )&sRequest.ifr_addr )->sin_addr ) );
	nResult = ioctl( nSocket, SIOCGIFNETMASK, &sRequest );
	printf( "mask: %d %s\n", nResult, inet_ntoa( ( ( struct sockaddr_in * )&sRequest.ifr_netmask )->sin_addr ) );
	nResult = ioctl( nSocket, SIOCGIFFLAGS, &sRequest );
	printf( "flags: %d up %d running %d loopback %d\n", nResult, ( sRequest.ifr_flags & IFF_UP ) != 0, ( sRequest.ifr_flags & IFF_RUNNING ) != 0, ( sRequest.ifr_flags & IFF_LOOPBACK ) != 0 );
	nResult = ioctl( nSocket, SIOCGIFHWADDR, &sRequest );
	printf( "hardware address: %d", nResult );
	for ( i = 0; i < 6; ++i )
	{
		printf( "%c%02x", i == 0 ? ' ' : ':', ( unsigned char )sRequest.ifr_hwaddr.sa_data[i] );
	}
	printf( "\n" );

	strcpy( sRequest.ifr_name, "none" );
	errno = 0;
	nResult = ioctl( nSocket, SIOCGIFADDR, &sRequest );
	printf( "no such interface: %d %s\n", nResult, strerror( errno ) );
	close( nSocket );
}

/* A question to the name server, by hand: any answer will do, since what
 * it knows is not ours to say.
 */
static void name_server( void )
{
	static const unsigned char anQuery[] = {
		0x12, 0x34, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0,
		9, 'l', 'o', 'c', 'a', 'l', 'h', 'o', 's', 't', 0, 0, 1, 0, 1
	};
	unsigned char anAnswer[512];
	struct sockaddr_in sAddress;
	struct pollfd sPoll;
	int nSocket = socket( AF_INET, SOCK_DGRAM, 0 );
	int nResult;

	memset( &sAddress, 0, sizeof( sAddress ) );
	sAddress.sin_family = AF_INET;
	sAddress.sin_port = htons( 53 );
	sAddress.sin_addr.s_addr = inet_addr( "10.0.2.3" );
	nResult = sendto( nSocket, anQuery, sizeof( anQuery ), 0, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	printf( "question to the name server: %d\n", nResult );
	sPoll.fd = nSocket;
	sPoll.events = POLLIN;
	nResult = poll( &sPoll, 1, 10000 );
	printf( "answer in time: %d", nResult );
	if ( nResult == 1 )
	{
		nResult = recv( nSocket, anAnswer, sizeof( anAnswer ), 0 );
		printf( " ours %d", nResult >= 12 && anAnswer[0] == 0x12 && anAnswer[1] == 0x34 && ( anAnswer[2] & 0x80 ) != 0 );
	}
	printf( "\n" );
	close( nSocket );
}

static void web_server( void )
{
	static const char zRequest[] = "GET /hello.txt HTTP/1.1\r\nHost: webhost\r\n\r\n";
	struct addrinfo sHints;
	struct addrinfo *psFound = NULL;
	char zText[256];
	int nSocket;
	int nResult;
	int nSize = 0;

	memset( &sHints, 0, sizeof( sHints ) );
	sHints.ai_family = AF_INET;
	sHints.ai_socktype = SOCK_STREAM;
	nResult = getaddrinfo( "webhost", "80", &sHints, &psFound );
	printf( "webhost: %d", nResult );
	if ( nResult != 0 )
	{
		printf( " %s\n", gai_strerror( nResult ) );
		return;
	}
	printf( " %s\n", inet_ntoa( ( ( struct sockaddr_in * )psFound->ai_addr )->sin_addr ) );
	nSocket = socket( psFound->ai_family, psFound->ai_socktype, psFound->ai_protocol );
	nResult = connect( nSocket, psFound->ai_addr, psFound->ai_addrlen );
	printf( "connect: %d\n", nResult );
	nResult = write( nSocket, zRequest, strlen( zRequest ) );
	printf( "request: %d of %d\n", nResult, ( int )strlen( zRequest ) );
	while ( nSize < ( int )sizeof( zText ) - 1 && ( nResult = read( nSocket, zText + nSize, sizeof( zText ) - 1 - nSize ) ) > 0 )
	{
		nSize += nResult;
	}
	zText[nSize] = '\0';
	printf( "end of answer: %d, first line: %.15s, body: %s", nResult, zText, strstr( zText, "\r\n\r\n" ) != NULL ? strstr( zText, "\r\n\r\n" ) + 4 : "none\n" );
	close( nSocket );
	freeaddrinfo( psFound );
}

int main( void )
{
	interfaces();
	name_server();
	web_server();
	printf( "done\n" );
	return ( 0 );
}
