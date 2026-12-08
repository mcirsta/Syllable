/* Local sockets (AF_UNIX): pairs, sockets with a path in /tmp, which is
 * tmpfs, and sockets with an abstract name. Runs on our own image.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define SOCKET_PATH "/tmp/test.socket"

static volatile int g_nPipeSignals = 0;

static void pipe_signal( int nSignal )
{
	++g_nPipeSignals;
}

static int path_address( struct sockaddr_un *psAddress, const char *pzPath )
{
	memset( psAddress, 0, sizeof( *psAddress ) );
	psAddress->sun_family = AF_UNIX;
	strcpy( psAddress->sun_path, pzPath );
	return ( offsetof( struct sockaddr_un, sun_path ) + strlen( pzPath ) + 1 );
}

static void pairs( void )
{
	struct ucred sCred;
	struct pollfd sPoll;
	socklen_t nSize;
	char zText[32];
	int anFiles[2] = { -1, -1 };
	int nResult = socketpair( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, anFiles );
	int nCount;

	printf( "socketpair: %d close-on-exec %d %d\n", nResult, fcntl( anFiles[0], F_GETFD ) == FD_CLOEXEC, fcntl( anFiles[1], F_GETFD ) == FD_CLOEXEC );

	sPoll.fd = anFiles[1];
	sPoll.events = POLLIN | POLLOUT;
	nResult = poll( &sPoll, 1, 0 );
	printf( "poll of an empty one: %d in %d out %d\n", nResult, ( sPoll.revents & POLLIN ) != 0, ( sPoll.revents & POLLOUT ) != 0 );
	errno = 0;
	nResult = recv( anFiles[1], zText, sizeof( zText ), MSG_DONTWAIT );
	printf( "nothing to read: %d %s\n", nResult, strerror( errno ) );

	memset( zText, 0, sizeof( zText ) );
	nResult = write( anFiles[0], "one way", 7 );
	ioctl( anFiles[1], FIONREAD, &nCount );
	printf( "write: %d waiting: %d", nResult, nCount );
	nResult = recv( anFiles[1], zText, sizeof( zText ) - 1, MSG_PEEK );
	printf( " peek: %d %s", nResult, zText );
	memset( zText, 0, sizeof( zText ) );
	nResult = read( anFiles[1], zText, 3 );
	printf( " read: %d %s", nResult, zText );
	nResult = read( anFiles[1], zText, sizeof( zText ) - 1 );
	zText[nResult > 0 ? nResult : 0] = '\0';
	printf( " read: %d %s\n", nResult, zText );
	nResult = send( anFiles[1], "and back", 8, 0 );
	memset( zText, 0, sizeof( zText ) );
	printf( "send: %d", nResult );
	nResult = read( anFiles[0], zText, sizeof( zText ) - 1 );
	printf( " read: %d %s\n", nResult, zText );

	nSize = sizeof( sCred );
	memset( &sCred, -1, sizeof( sCred ) );
	nResult = getsockopt( anFiles[0], SOL_SOCKET, SO_PEERCRED, &sCred, &nSize );
	printf( "who is at the other end: %d size %d this process %d user %d group %d\n", nResult, ( int )nSize, sCred.pid == getpid(), ( int )sCred.uid, ( int )sCred.gid );

	nResult = shutdown( anFiles[0], SHUT_WR );
	printf( "shutdown: %d", nResult );
	nResult = read( anFiles[1], zText, sizeof( zText ) );
	printf( " end of data: %d", nResult );
	nResult = write( anFiles[1], "still", 5 );
	printf( " the other way: %d", nResult );
	nResult = read( anFiles[0], zText, sizeof( zText ) );
	printf( " %d\n", nResult );

	close( anFiles[1] );
	nResult = read( anFiles[0], zText, sizeof( zText ) );
	printf( "the other end closed: read %d", nResult );
	shutdown( anFiles[0], SHUT_RD );
	close( anFiles[0] );

	socketpair( AF_UNIX, SOCK_STREAM, 0, anFiles );
	close( anFiles[1] );
	errno = 0;
	nResult = send( anFiles[0], "x", 1, MSG_NOSIGNAL );
	printf( " send %d %s signals %d", nResult, strerror( errno ), g_nPipeSignals );
	errno = 0;
	nResult = write( anFiles[0], "x", 1 );
	printf( " write %d %s signals %d\n", nResult, strerror( errno ), g_nPipeSignals );
	close( anFiles[0] );

	errno = 0;
	nResult = socketpair( AF_INET, SOCK_STREAM, 0, anFiles );
	printf( "a pair of internet sockets: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = socket( AF_UNIX, SOCK_DGRAM, 0 );
	printf( "a local socket for datagrams: %d %s\n", nResult < 0 ? -1 : 0, strerror( errno ) );
	if ( nResult >= 0 )
	{
		close( nResult );
	}
}

/* The child connects, says hello, reads the answer and then sends much
 * more than a socket holds, which the parent adds up.
 */
static void child( const struct sockaddr_un *psAddress, int nAddressSize )
{
	char acData[1000];
	char zText[16];
	int nSocket = socket( AF_UNIX, SOCK_STREAM, 0 );
	int i;

	if ( connect( nSocket, ( const struct sockaddr * )psAddress, nAddressSize ) < 0 )
	{
		_exit( 10 );
	}
	if ( write( nSocket, "hello", 5 ) != 5 || read( nSocket, zText, sizeof( zText ) ) != 6 || memcmp( zText, "answer", 6 ) != 0 )
	{
		_exit( 11 );
	}
	for ( i = 0; i < ( int )sizeof( acData ); ++i )
	{
		acData[i] = i % 7;
	}
	for ( i = 0; i < 200; ++i )
	{
		if ( write( nSocket, acData, sizeof( acData ) ) != sizeof( acData ) )
		{
			_exit( 12 );
		}
	}
	close( nSocket );
	_exit( 0 );
}

static void serve( int nListener, const struct sockaddr_un *psAddress, int nAddressSize )
{
	struct sockaddr_un sPeer;
	struct sockaddr_un sName;
	struct pollfd sPoll;
	socklen_t nSize;
	char acData[3000];
	char zText[16];
	long nTotal = 0;
	long nSum = 0;
	int nStatus = -1;
	int nSocket;
	int nResult;
	int i;
	pid_t nChild;

	sPoll.fd = nListener;
	sPoll.events = POLLIN;
	fcntl( nListener, F_SETFL, O_NONBLOCK );
	errno = 0;
	nResult = accept( nListener, NULL, NULL );
	printf( " nobody yet: poll %d accept %d %s\n", poll( &sPoll, 1, 0 ), nResult, strerror( errno ) );
	fcntl( nListener, F_SETFL, 0 );

	fflush( stdout );
	nChild = fork();
	if ( nChild == 0 )
	{
		child( psAddress, nAddressSize );
	}
	nSize = sizeof( sPeer );
	memset( &sPeer, 0, sizeof( sPeer ) );
	nSocket = accept4( nListener, ( struct sockaddr * )&sPeer, &nSize, SOCK_CLOEXEC );
	printf( " accept4: %d from family %d size %d close-on-exec %d\n", nSocket >= 0, sPeer.sun_family == AF_UNIX, ( int )nSize, fcntl( nSocket, F_GETFD ) == FD_CLOEXEC );
	nSize = sizeof( sName );
	memset( &sName, 0, sizeof( sName ) );
	nResult = getsockname( nSocket, ( struct sockaddr * )&sName, &nSize );
	printf( " its name: %d the listener's %d\n", nResult, ( int )nSize == nAddressSize && memcmp( &sName, psAddress, nAddressSize ) == 0 );

	memset( zText, 0, sizeof( zText ) );
	nResult = read( nSocket, zText, sizeof( zText ) - 1 );
	printf( " read: %d %s", nResult, zText );
	nResult = write( nSocket, "answer", 6 );
	printf( " write: %d\n", nResult );
	while ( ( nResult = read( nSocket, acData, sizeof( acData ) ) ) > 0 )
	{
		nTotal += nResult;
		for ( i = 0; i < nResult; ++i )
		{
			nSum += acData[i];
		}
	}
	waitpid( nChild, &nStatus, 0 );
	printf( " much data: %ld bytes, sum %ld, last read %d, the other end: status %d\n", nTotal, nSum, nResult, WEXITSTATUS( nStatus ) );
	close( nSocket );
}

static void paths( void )
{
	struct sockaddr_un sAddress;
	struct stat sStat;
	int nAddressSize = path_address( &sAddress, SOCKET_PATH );
	int nListener = socket( AF_UNIX, SOCK_STREAM, 0 );
	int nOther = socket( AF_UNIX, SOCK_STREAM, 0 );
	int nResult;

	errno = 0;
	nResult = connect( nOther, ( struct sockaddr * )&sAddress, nAddressSize );
	printf( "connect to no such path: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = listen( nListener, 5 );
	printf( "listen without a name: %d %s\n", nResult, strerror( errno ) );

	nResult = bind( nListener, ( struct sockaddr * )&sAddress, nAddressSize );
	memset( &sStat, 0, sizeof( sStat ) );
	printf( "bind: %d", nResult );
	nResult = stat( SOCKET_PATH, &sStat );
	printf( " stat: %d is a socket %d", nResult, S_ISSOCK( sStat.st_mode ) );
	errno = 0;
	nResult = open( SOCKET_PATH, O_RDWR );
	printf( " open: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = bind( nOther, ( struct sockaddr * )&sAddress, nAddressSize );
	printf( "bind to the same path: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = connect( nOther, ( struct sockaddr * )&sAddress, nAddressSize );
	printf( "connect before listen: %d %s\n", nResult, strerror( errno ) );

	nResult = listen( nListener, 5 );
	printf( "listen: %d\n", nResult );
	serve( nListener, &sAddress, nAddressSize );

	close( nListener );
	errno = 0;
	nResult = connect( nOther, ( struct sockaddr * )&sAddress, nAddressSize );
	printf( "connect when nobody listens any more: %d %s\n", nResult, strerror( errno ) );
	nResult = unlink( SOCKET_PATH );
	printf( "unlink: %d", nResult );
	errno = 0;
	nResult = stat( SOCKET_PATH, &sStat );
	printf( " stat: %d %s\n", nResult, strerror( errno ) );

	nAddressSize = path_address( &sAddress, "/tmp" );
	errno = 0;
	nResult = connect( nOther, ( struct sockaddr * )&sAddress, nAddressSize );
	printf( "connect to a directory: %d %s\n", nResult, strerror( errno ) );
	nAddressSize = path_address( &sAddress, "/test.socket" );
	errno = 0;
	nResult = bind( nOther, ( struct sockaddr * )&sAddress, nAddressSize );
	printf( "bind on the CD: %d %s\n", nResult, strerror( errno ) );
	close( nOther );
}

static void abstract_names( void )
{
	struct sockaddr_un sAddress;
	int nAddressSize = offsetof( struct sockaddr_un, sun_path ) + 1 + 4;
	int nListener = socket( AF_UNIX, SOCK_STREAM, 0 );
	int nOther = socket( AF_UNIX, SOCK_STREAM, 0 );
	int nResult;

	memset( &sAddress, 0, sizeof( sAddress ) );
	sAddress.sun_family = AF_UNIX;
	memcpy( sAddress.sun_path + 1, "name", 4 );

	nResult = bind( nListener, ( struct sockaddr * )&sAddress, nAddressSize );
	printf( "bind to a name that is no path: %d", nResult );
	errno = 0;
	nResult = bind( nOther, ( struct sockaddr * )&sAddress, nAddressSize );
	printf( " again: %d %s", nResult, strerror( errno ) );
	nResult = listen( nListener, 5 );
	printf( " listen: %d\n", nResult );
	serve( nListener, &sAddress, nAddressSize );
	close( nListener );
	close( nOther );
}

/* What if_nametoindex() and if_indextoname() of the C library ask, on a
 * socket of the kind there is: the C library takes a datagram socket.
 */
static void interface_numbers( void )
{
	struct ifreq sRequest;
	int nSocket = socket( AF_UNIX, SOCK_STREAM, 0 );
	int nResult;

	memset( &sRequest, 0, sizeof( sRequest ) );
	strcpy( sRequest.ifr_name, "loopback" );
	nResult = ioctl( nSocket, SIOCGIFINDEX, &sRequest );
	printf( "the number of the loopback interface: %d %d", nResult, sRequest.ifr_ifindex );
	memset( sRequest.ifr_name, 0, sizeof( sRequest.ifr_name ) );
	nResult = ioctl( nSocket, SIOCGIFNAME, &sRequest );
	printf( ", its name: %d %s", nResult, sRequest.ifr_name );
	strcpy( sRequest.ifr_name, "none" );
	errno = 0;
	nResult = ioctl( nSocket, SIOCGIFINDEX, &sRequest );
	printf( ", of no interface: %d %s\n", nResult, strerror( errno ) );
	close( nSocket );
}

int main( void )
{
	signal( SIGPIPE, pipe_signal );
	pairs();
	paths();
	abstract_names();
	interface_numbers();
	printf( "done\n" );
	return ( 0 );
}
