/* The network through a card, on our own image: internet_test.sh has set
 * the interface up with ifconfig before this runs. QEMU gives the guest
 * the address 10.0.2.15, a gateway at 10.0.2.2, a name server at 10.0.2.3
 * and, for this test, a web server at 10.0.2.100 (internet_http.sh), which
 * /etc/hosts calls webhost. The test makes the guest's network the first
 * sixteen addresses only, so that the web server is reached through the
 * gateway, when there is a route.
 *
 * "lookup" asks the C library for names that only a name server knows.
 * The name server is a child of the test, at the guest's own address,
 * which internet_test.sh has written to /run/resolv.conf, so that what it
 * answers is ours to say: named.test is 10.1.2.3, and nothing else is.
 *
 * "silent" connects to an address of the network that nobody has, so that
 * no answer ever comes.
 *
 * internet interfaces | names | lookup | web | silent
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netpacket/packet.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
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

/* What the C library learns over a netlink socket. */
static void netlink_lists( void )
{
	struct ifaddrs *psList = NULL;
	struct ifaddrs *psEntry;
	struct if_nameindex *pasNames;
	int nResult = getifaddrs( &psList );
	int i;

	printf( "getifaddrs: %d\n", nResult );
	for ( psEntry = ( nResult == 0 ) ? psList : NULL; psEntry != NULL; psEntry = psEntry->ifa_next )
	{
		printf( " %s up %d", psEntry->ifa_name, ( psEntry->ifa_flags & IFF_UP ) != 0 );
		if ( psEntry->ifa_addr == NULL )
		{
			printf( " no address\n" );
		}
		else if ( psEntry->ifa_addr->sa_family == AF_PACKET )
		{
			struct sockaddr_ll *psLink = ( struct sockaddr_ll * )psEntry->ifa_addr;

			printf( " hardware, number %d, %d bytes", psLink->sll_ifindex, psLink->sll_halen );
			for ( i = 0; i < psLink->sll_halen; ++i )
			{
				printf( "%c%02x", i == 0 ? ' ' : ':', psLink->sll_addr[i] );
			}
			printf( "\n" );
		}
		else if ( psEntry->ifa_addr->sa_family == AF_INET )
		{
			printf( " address %s", inet_ntoa( ( ( struct sockaddr_in * )psEntry->ifa_addr )->sin_addr ) );
			printf( " mask %s", psEntry->ifa_netmask != NULL ? inet_ntoa( ( ( struct sockaddr_in * )psEntry->ifa_netmask )->sin_addr ) : "none" );
			if ( ( psEntry->ifa_flags & IFF_BROADCAST ) != 0 && psEntry->ifa_broadaddr != NULL )
			{
				printf( " broadcast %s", inet_ntoa( ( ( struct sockaddr_in * )psEntry->ifa_broadaddr )->sin_addr ) );
			}
			printf( "\n" );
		}
		else
		{
			printf( " family %d\n", psEntry->ifa_addr->sa_family );
		}
	}
	if ( nResult == 0 )
	{
		freeifaddrs( psList );
	}

	pasNames = if_nameindex();
	printf( "if_nameindex: %d:", pasNames != NULL );
	for ( i = 0; pasNames != NULL && pasNames[i].if_index != 0; ++i )
	{
		printf( " %u %s", pasNames[i].if_index, pasNames[i].if_name );
	}
	printf( "\n" );
	if ( pasNames != NULL )
	{
		if_freenameindex( pasNames );
	}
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

/* The name server of "lookup": answers until it is killed. */
static void serve_names( int nSocket )
{
	static const unsigned char anName[] = { 5, 'n', 'a', 'm', 'e', 'd', 4, 't', 'e', 's', 't', 0 };
	static const unsigned char anRecord[] = { 0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 10, 1, 2, 3 };
	unsigned char anMessage[512 + sizeof( anRecord )];
	struct sockaddr_in sFrom;

	for ( ;; )
	{
		socklen_t nFromSize = sizeof( sFrom );
		int nSize = recvfrom( nSocket, anMessage, 512, 0, ( struct sockaddr * )&sFrom, &nFromSize );
		int nEnd = 12;
		int bKnown;

		if ( nSize < 12 )
		{
			continue;
		}
		/* the question: a name, its type and its class */
		while ( nEnd < nSize && anMessage[nEnd] != 0 )
		{
			nEnd += anMessage[nEnd] + 1;
		}
		nEnd += 5;
		if ( nEnd > nSize )
		{
			continue;
		}
		bKnown = nEnd == 12 + ( int )sizeof( anName ) + 4 && memcmp( anMessage + 12, anName, sizeof( anName ) ) == 0;
		anMessage[2] = 0x81;
		anMessage[3] = bKnown ? 0x80 : 0x83;	/* no such name */
		memset( anMessage + 6, 0, 6 );
		if ( bKnown && anMessage[nEnd - 4] == 0 && anMessage[nEnd - 3] == 1 )
		{
			/* an address of the internet's version 4 was asked for */
			memcpy( anMessage + nEnd, anRecord, sizeof( anRecord ) );
			nEnd += sizeof( anRecord );
			anMessage[7] = 1;
		}
		sendto( nSocket, anMessage, nEnd, 0, ( struct sockaddr * )&sFrom, nFromSize );
	}
}

static void look_up( const char *pzName, int nFamily )
{
	struct addrinfo sHints;
	struct addrinfo *psFound = NULL;
	struct addrinfo *psEntry;
	int nResult;

	memset( &sHints, 0, sizeof( sHints ) );
	sHints.ai_family = nFamily;
	sHints.ai_socktype = SOCK_STREAM;
	nResult = getaddrinfo( pzName, NULL, &sHints, &psFound );
	printf( " %s: %d", pzName, nResult );
	if ( nResult != 0 )
	{
		printf( " %s\n", gai_strerror( nResult ) );
		return;
	}
	for ( psEntry = psFound; psEntry != NULL; psEntry = psEntry->ai_next )
	{
		printf( " %s", psEntry->ai_family == AF_INET ? inet_ntoa( ( ( struct sockaddr_in * )psEntry->ai_addr )->sin_addr ) : "of another family" );
	}
	printf( "\n" );
	freeaddrinfo( psFound );
}

static void lookup( void )
{
	struct sockaddr_in sAddress;
	struct hostent *psHost;
	int nSocket = socket( AF_INET, SOCK_DGRAM, 0 );
	int nStatus;
	int nResult;
	pid_t nChild;

	memset( &sAddress, 0, sizeof( sAddress ) );
	sAddress.sin_family = AF_INET;
	sAddress.sin_port = htons( 53 );
	sAddress.sin_addr.s_addr = inet_addr( "10.0.2.15" );
	nResult = bind( nSocket, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	printf( "a name server of our own: %d\n", nResult );
	fflush( stdout );
	nChild = fork();
	if ( nChild == 0 )
	{
		serve_names( nSocket );
	}
	close( nSocket );
	look_up( "named.test", AF_INET );
	look_up( "named.test", AF_UNSPEC );
	look_up( "nothere.test", AF_UNSPEC );
	look_up( "webhost", AF_UNSPEC );
	psHost = gethostbyname( "named.test" );
	printf( " gethostbyname: %s\n", psHost != NULL ? inet_ntoa( *( struct in_addr * )psHost->h_addr ) : hstrerror( h_errno ) );
	kill( nChild, SIGKILL );
	waitpid( nChild, &nStatus, 0 );
}

static void nothing( int nSignal )
{
}

static void silent( void )
{
	struct itimerval sTimer = { { 0, 100000 }, { 0, 100000 } };
	struct sigaction sAction = { .sa_handler = nothing };
	struct sockaddr_in sAddress;
	struct pollfd sPoll;
	int nResult;

	memset( &sAddress, 0, sizeof( sAddress ) );
	sAddress.sin_family = AF_INET;
	sAddress.sin_port = htons( 80 );
	sAddress.sin_addr.s_addr = inet_addr( "10.0.2.14" );
	sPoll.fd = socket( AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0 );
	sPoll.events = POLLOUT;
	nResult = connect( sPoll.fd, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	printf( "no answer: %d %s", nResult, strerror( errno ) );
	printf( ", poll: %d", poll( &sPoll, 1, 100 ) );
	nResult = connect( sPoll.fd, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	printf( ", again: %d %s\n", nResult, strerror( errno ) );

	/* a call that waits is ended by a signal, and so is the next one */
	sigaction( SIGALRM, &sAction, NULL );
	setitimer( ITIMER_REAL, &sTimer, NULL );
	fcntl( sPoll.fd, F_SETFL, 0 );
	nResult = connect( sPoll.fd, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	printf( "with a signal: %d %s", nResult, strerror( errno ) );
	close( sPoll.fd );
	sPoll.fd = socket( AF_INET, SOCK_STREAM, 0 );
	nResult = connect( sPoll.fd, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	printf( ", another: %d %s", nResult, strerror( errno ) );
	nResult = connect( sPoll.fd, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	printf( ", again: %d %s\n", nResult, strerror( errno ) );
	close( sPoll.fd );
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
	errno = 0;
	nResult = connect( nSocket, psFound->ai_addr, psFound->ai_addrlen );
	printf( "connect: %d %s\n", nResult, strerror( errno ) );
	if ( nResult < 0 )
	{
		close( nSocket );
		freeaddrinfo( psFound );
		return;
	}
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

int main( int argc, char **argv )
{
	if ( argc == 2 && strcmp( argv[1], "interfaces" ) == 0 )
	{
		interfaces();
		netlink_lists();
	}
	else if ( argc == 2 && strcmp( argv[1], "names" ) == 0 )
	{
		name_server();
	}
	else if ( argc == 2 && strcmp( argv[1], "lookup" ) == 0 )
	{
		lookup();
	}
	else if ( argc == 2 && strcmp( argv[1], "web" ) == 0 )
	{
		web_server();
	}
	else if ( argc == 2 && strcmp( argv[1], "silent" ) == 0 )
	{
		silent();
	}
	else
	{
		return ( 1 );
	}
	return ( 0 );
}
