/*
 * Test program for the Linux system calls, built against musl:
 * sockets. A connection and datagrams over the loopback address, the
 * addresses the kernel reports, options, connect() that does not wait or
 * that signals end, and the cases that must fail.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#define CONNECTIONS	200

static struct sockaddr_in loopback( int nPort )
{
	struct sockaddr_in sAddress;

	memset( &sAddress, 0, sizeof( sAddress ) );
	sAddress.sin_family = AF_INET;
	sAddress.sin_addr.s_addr = htonl( INADDR_LOOPBACK );
	sAddress.sin_port = htons( nPort );
	return ( sAddress );
}

static int is_loopback( const struct sockaddr_in *psAddress, socklen_t nSize )
{
	return ( nSize == sizeof( *psAddress ) && psAddress->sin_family == AF_INET && psAddress->sin_addr.s_addr == htonl( INADDR_LOOPBACK ) );
}

static void connection( void )
{
	struct sockaddr_in sAddress = loopback( 0 );
	struct sockaddr_in sPeer;
	struct pollfd sPoll;
	socklen_t nSize = sizeof( sAddress );
	char zText[64];
	int nStatus = 0;
	int nValue = 1;
	int nListen;
	int nFile;
	int nResult;
	int nPort;
	pid_t hChild;

	nListen = socket( AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0 );
	printf( "socket: %d close-on-exec %d\n", nListen >= 0, fcntl( nListen, F_GETFD ) );
	nResult = setsockopt( nListen, SOL_SOCKET, SO_REUSEADDR, &nValue, sizeof( nValue ) );
	nValue = 0;
	nSize = sizeof( nValue );
	printf( "setsockopt: %d getsockopt: %d", nResult, getsockopt( nListen, SOL_SOCKET, SO_REUSEADDR, &nValue, &nSize ) );
	printf( " value %d size %d\n", nValue, ( int )nSize );

	nResult = bind( nListen, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	printf( "bind: %d listen: %d\n", nResult, listen( nListen, 5 ) );
	nSize = sizeof( sAddress );
	nResult = getsockname( nListen, ( struct sockaddr * )&sAddress, &nSize );
	nPort = ntohs( sAddress.sin_port );
	printf( "getsockname: %d loopback %d port chosen %d\n", nResult, is_loopback( &sAddress, nSize ), nPort != 0 );

	/* nobody has connected yet */
	sPoll.fd = nListen;
	sPoll.events = POLLIN;
	printf( "poll before: %d", poll( &sPoll, 1, 0 ) );
	fcntl( nListen, F_SETFL, O_NONBLOCK );
	errno = 0;
	nResult = accept( nListen, NULL, NULL );
	printf( " accept without waiting: %d %s\n", nResult, strerror( errno ) );
	fcntl( nListen, F_SETFL, 0 );

	hChild = fork();
	if ( hChild == 0 )
	{
		struct iovec asParts[2] = { { "two ", 4 }, { "parts", 5 } };
		struct msghdr sMsg;
		int nGot;

		close( nListen );
		nFile = socket( AF_INET, SOCK_STREAM, 0 );
		sAddress = loopback( nPort );
		if ( connect( nFile, ( struct sockaddr * )&sAddress, sizeof( sAddress ) ) < 0 )
		{
			_exit( 10 );
		}
		nValue = 1;
		if ( setsockopt( nFile, IPPROTO_TCP, TCP_NODELAY, &nValue, sizeof( nValue ) ) < 0 )
		{
			_exit( 11 );
		}
		if ( send( nFile, "hello", 5, MSG_NOSIGNAL ) != 5 )
		{
			_exit( 12 );
		}
		nGot = recv( nFile, zText, sizeof( zText ), 0 );
		if ( nGot != 5 || memcmp( zText, "HELLO", 5 ) != 0 )
		{
			_exit( 13 );
		}
		memset( &sMsg, 0, sizeof( sMsg ) );
		sMsg.msg_iov = asParts;
		sMsg.msg_iovlen = 2;
		if ( sendmsg( nFile, &sMsg, 0 ) != 9 )
		{
			_exit( 14 );
		}
		/* the end of the data, sent by shutdown(), is what the parent waits for */
		shutdown( nFile, SHUT_WR );
		nGot = read( nFile, zText, sizeof( zText ) );
		close( nFile );
		_exit( ( nGot == 0 ) ? 0 : 15 );
	}

	printf( "poll: %d", poll( &sPoll, 1, 10000 ) );
	nSize = sizeof( sPeer );
	nFile = accept4( nListen, ( struct sockaddr * )&sPeer, &nSize, SOCK_CLOEXEC );
	printf( " accept4: %d from loopback %d close-on-exec %d\n", nFile >= 0, is_loopback( &sPeer, nSize ), fcntl( nFile, F_GETFD ) );
	nSize = sizeof( sAddress );
	nResult = getpeername( nFile, ( struct sockaddr * )&sAddress, &nSize );
	printf( "getpeername: %d same as accept %d\n", nResult, sAddress.sin_port == sPeer.sin_port && is_loopback( &sAddress, nSize ) );

	memset( zText, 0, sizeof( zText ) );
	nResult = recv( nFile, zText, 5, MSG_PEEK );
	printf( "peek: %d %s", nResult, zText );
	memset( zText, 0, sizeof( zText ) );
	nResult = recv( nFile, zText, sizeof( zText ) - 1, 0 );
	printf( " recv: %d %s\n", nResult, zText );
	nResult = write( nFile, "HELLO", 5 );
	{
		char zFirst[8];
		char zSecond[8];
		struct iovec asParts[2] = { { zFirst, 4 }, { zSecond, 7 } };
		struct msghdr sMsg;
		int nGot = 0;

		memset( zFirst, 0, sizeof( zFirst ) );
		memset( zSecond, 0, sizeof( zSecond ) );
		memset( &sMsg, 0, sizeof( sMsg ) );
		sMsg.msg_iov = asParts;
		sMsg.msg_iovlen = 2;
		/* the two parts may come in more than one piece */
		while ( nGot < 9 )
		{
			int nPart = recvmsg( nFile, &sMsg, 0 );

			if ( nPart <= 0 )
			{
				break;
			}
			nGot += nPart;
			if ( nGot < 4 )
			{
				asParts[0].iov_base = zFirst + nGot;
				asParts[0].iov_len = 4 - nGot;
			}
			else
			{
				asParts[0].iov_base = zSecond + nGot - 4;
				asParts[0].iov_len = 9 - nGot;
				sMsg.msg_iovlen = 1;
			}
		}
		printf( "write: %d recvmsg: %d [%s][%s]\n", nResult, nGot, zFirst, zSecond );
	}
	nResult = read( nFile, zText, sizeof( zText ) );
	printf( "end of data: %d\n", nResult );
	close( nFile );
	waitpid( hChild, &nStatus, 0 );
	printf( "the other end: status %d\n", WEXITSTATUS( nStatus ) );
	close( nListen );

	/* nobody listens there now */
	nFile = socket( AF_INET, SOCK_STREAM, 0 );
	sAddress = loopback( nPort );
	errno = 0;
	nResult = connect( nFile, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	printf( "connect to a closed port: %d %s\n", nResult, strerror( errno ) );
	close( nFile );
}

/* A socket that listens on a port of its own, which goes into *psAddress. */
static int listener( struct sockaddr_in *psAddress )
{
	socklen_t nSize = sizeof( *psAddress );
	int nListen = socket( AF_INET, SOCK_STREAM, 0 );

	*psAddress = loopback( 0 );
	bind( nListen, ( struct sockaddr * )psAddress, nSize );
	listen( nListen, 5 );
	getsockname( nListen, ( struct sockaddr * )psAddress, &nSize );
	return ( nListen );
}

static int socket_error( int nFile )
{
	int nError = -1;
	socklen_t nSize = sizeof( nError );

	getsockopt( nFile, SOL_SOCKET, SO_ERROR, &nError, &nSize );
	return ( nError );
}

static const char *try_connect( int nFile, const struct sockaddr_in *psAddress )
{
	return ( ( connect( nFile, ( const struct sockaddr * )psAddress, sizeof( *psAddress ) ) == 0 ) ? "connected" : strerror( errno ) );
}

static void connect_without_waiting( void )
{
	struct sockaddr_in sAddress;
	struct pollfd sPoll;
	int nListen = listener( &sAddress );

	sPoll.fd = socket( AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0 );
	sPoll.events = POLLOUT;
	printf( "without waiting: %s", try_connect( sPoll.fd, &sAddress ) );
	printf( ", poll: %d", poll( &sPoll, 1, 10000 ) );
	printf( ", error %d", socket_error( sPoll.fd ) );
	printf( ", again: %s", try_connect( sPoll.fd, &sAddress ) );
	printf( ", again: %s\n", try_connect( sPoll.fd, &sAddress ) );
	close( sPoll.fd );
	close( nListen );

	sPoll.fd = socket( AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0 );
	printf( "to a closed port: %s", try_connect( sPoll.fd, &sAddress ) );
	printf( ", poll: %d", poll( &sPoll, 1, 10000 ) );
	printf( ", error: %s", strerror( socket_error( sPoll.fd ) ) );
	printf( ", again: %s\n", try_connect( sPoll.fd, &sAddress ) );
	close( sPoll.fd );
}

static volatile sig_atomic_t g_nSignals;

static void count_signal( int nSignal )
{
	g_nSignals++;
}

/* Connects again and again while another process sends signals. Each time
 * connect() says that it is done there must be a connection. */
static void connect_with_signals( const char *pzName, int nFlags )
{
	struct sigaction sAction = { .sa_handler = count_signal, .sa_flags = nFlags };
	struct sockaddr_in sAddress;
	int nListen = listener( &sAddress );
	int nConnected = 0;
	int nEnded = 0;
	pid_t hChild;
	int i;

	sigaction( SIGUSR1, &sAction, NULL );
	hChild = fork();
	if ( hChild == 0 )
	{
		for ( ;; )
		{
			kill( getppid(), SIGUSR1 );
			usleep( 100 );
		}
	}
	for ( i = 0; i < CONNECTIONS; ++i )
	{
		int nFile = socket( AF_INET, SOCK_STREAM, 0 );
		int nOther;
		char cByte = 0;

		while ( connect( nFile, ( struct sockaddr * )&sAddress, sizeof( sAddress ) ) < 0 )
		{
			if ( errno != EINTR )
			{
				printf( "connect: %s\n", strerror( errno ) );
				break;
			}
			nEnded++;
		}
		if ( send( nFile, "x", 1, MSG_NOSIGNAL ) == 1 )
		{
			while ( ( nOther = accept( nListen, NULL, NULL ) ) < 0 && errno == EINTR )
				;
			while ( recv( nOther, &cByte, 1, 0 ) < 0 && errno == EINTR )
				;
			nConnected += ( cByte == 'x' );
			close( nOther );
		}
		close( nFile );
	}
	kill( hChild, SIGKILL );
	while ( waitpid( hChild, NULL, 0 ) < 0 && errno == EINTR )
		;
	signal( SIGUSR1, SIG_DFL );
	close( nListen );
	printf( "%s: %d of %d connected, signals came %d", pzName, nConnected, CONNECTIONS, g_nSignals > 0 );
	if ( nFlags & SA_RESTART )
	{
		printf( ", calls that ended %d", nEnded );
	}
	printf( "\n" );
	fprintf( stderr, "(%d signals, %d calls ended)\n", ( int )g_nSignals, nEnded );
}

static void datagrams( void )
{
	struct sockaddr_in sAddress = loopback( 0 );
	struct sockaddr_in sFrom;
	socklen_t nSize = sizeof( sAddress );
	char zText[64];
	int nReceiver = socket( AF_INET, SOCK_DGRAM, 0 );
	int nSender = socket( AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0 );
	int nResult;

	nResult = bind( nReceiver, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	getsockname( nReceiver, ( struct sockaddr * )&sAddress, &nSize );
	printf( "datagram bind: %d port chosen %d\n", nResult, sAddress.sin_port != 0 );

	nResult = sendto( nSender, "datagram", 8, 0, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	memset( zText, 0, sizeof( zText ) );
	memset( &sFrom, 0, sizeof( sFrom ) );
	nSize = sizeof( sFrom );
	printf( "sendto: %d", nResult );
	nResult = recvfrom( nReceiver, zText, sizeof( zText ) - 1, 0, ( struct sockaddr * )&sFrom, &nSize );
	printf( " recvfrom: %d %s from loopback %d port %d\n", nResult, zText, is_loopback( &sFrom, nSize ), sFrom.sin_port != 0 );
	errno = 0;
	nResult = recv( nSender, zText, sizeof( zText ), 0 );
	printf( "nothing to receive: %d %s\n", nResult, strerror( errno ) );

	/* the answer goes to where the datagram came from */
	nResult = sendto( nReceiver, "answer", 6, 0, ( struct sockaddr * )&sFrom, nSize );
	fcntl( nSender, F_SETFL, 0 );
	memset( zText, 0, sizeof( zText ) );
	printf( "answer: %d", nResult );
	nResult = recv( nSender, zText, sizeof( zText ) - 1, 0 );
	printf( " %d %s\n", nResult, zText );
	close( nSender );
	close( nReceiver );
}

static void failures( void )
{
	struct sockaddr_in sAddress = loopback( 9 );
	int anPair[2];
	int nFile;
	int nResult;

	errno = 0;
	nResult = socket( AF_INET6, SOCK_STREAM, 0 );
	printf( "socket of a family there is not: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = socketpair( AF_INET, SOCK_STREAM, 0, anPair );
	printf( "pair of internet sockets: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = bind( 0, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	printf( "bind of a file: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = bind( 99, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	printf( "bind of nothing: %d %s\n", nResult, strerror( errno ) );
	nFile = socket( AF_INET, SOCK_STREAM, 0 );
	errno = 0;
	nResult = connect( nFile, ( struct sockaddr * )8, sizeof( sAddress ) );
	printf( "address from nowhere: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = connect( nFile, ( struct sockaddr * )&sAddress, 4000 );
	printf( "address too long: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = send( nFile, ( void * )8, 100, 0 );
	printf( "data from nowhere: %d %s\n", nResult, strerror( errno ) );
	close( nFile );
}

int main( void )
{
	setvbuf( stdout, NULL, _IONBF, 0 );
	connection();
	connect_without_waiting();
	connect_with_signals( "signals that restart calls", SA_RESTART );
	connect_with_signals( "signals that end calls", 0 );
	datagrams();
	failures();
	puts( "done" );
	return ( 0 );
}
