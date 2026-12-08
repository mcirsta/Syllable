/* Local sockets (AF_UNIX): pairs, sockets with a path in /tmp, which is
 * tmpfs, sockets with an abstract name, and datagrams. Runs on our own image.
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
	nResult = socket( AF_UNIX, SOCK_SEQPACKET, 0 );
	printf( "a local socket for packets in sequence: %d %s\n", nResult < 0 ? -1 : 0, strerror( errno ) );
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

static int abstract_address( struct sockaddr_un *psAddress, const char *pzName )
{
	memset( psAddress, 0, sizeof( *psAddress ) );
	psAddress->sun_family = AF_UNIX;
	memcpy( psAddress->sun_path + 1, pzName, strlen( pzName ) );
	return ( offsetof( struct sockaddr_un, sun_path ) + 1 + strlen( pzName ) );
}

static void datagram_pair( void )
{
	struct ucred sCred;
	struct pollfd sPoll;
	socklen_t nSize;
	char zText[32];
	int anFiles[2] = { -1, -1 };
	int nResult = socketpair( AF_UNIX, SOCK_DGRAM, 0, anFiles );
	int nCount = -1;

	printf( "a pair for datagrams: %d", nResult );
	nResult = send( anFiles[0], "one", 3, 0 );
	printf( " send: %d", nResult );
	nResult = send( anFiles[0], "three", 5, 0 );
	ioctl( anFiles[1], FIONREAD, &nCount );
	printf( " %d the next has: %d", nResult, nCount );
	sPoll.fd = anFiles[1];
	sPoll.events = POLLIN | POLLOUT;
	nResult = poll( &sPoll, 1, 0 );
	printf( " poll: %d in %d out %d\n", nResult, ( sPoll.revents & POLLIN ) != 0, ( sPoll.revents & POLLOUT ) != 0 );

	memset( zText, 0, sizeof( zText ) );
	nResult = recv( anFiles[1], zText, 2, 0 );
	printf( " read into two bytes: %d %s", nResult, zText );
	memset( zText, 0, sizeof( zText ) );
	nResult = recv( anFiles[1], zText, sizeof( zText ) - 1, MSG_PEEK );
	printf( " peek: %d %s", nResult, zText );
	nResult = recv( anFiles[1], zText, sizeof( zText ) - 1, 0 );
	printf( " read: %d %s", nResult, zText );
	errno = 0;
	nResult = recv( anFiles[1], zText, sizeof( zText ), MSG_DONTWAIT );
	printf( " nothing more: %d %s\n", nResult, strerror( errno ) );

	nSize = sizeof( sCred );
	memset( &sCred, -1, sizeof( sCred ) );
	nResult = getsockopt( anFiles[0], SOL_SOCKET, SO_PEERCRED, &sCred, &nSize );
	printf( " who is at the other end: %d this process %d\n", nResult, sCred.pid == getpid() );

	close( anFiles[1] );
	errno = 0;
	nResult = send( anFiles[0], "x", 1, 0 );
	printf( " the other end closed: send %d %s", nResult, strerror( errno ) );
	errno = 0;
	nResult = send( anFiles[0], "x", 1, 0 );
	printf( ", again %d %s, signals %d\n", nResult, strerror( errno ), g_nPipeSignals );
	close( anFiles[0] );
}

#define GRAM_PATH "/tmp/gram.socket"

static void datagrams( void )
{
	struct sockaddr_un sTo;
	struct sockaddr_un sFromName;
	struct sockaddr_un sFrom;
	struct sockaddr_un sOther;
	struct ucred sCred;
	socklen_t nSize;
	char acBig[20000];
	char zText[32];
	int nToSize = path_address( &sTo, GRAM_PATH );
	int nFromNameSize = abstract_address( &sFromName, "from" );
	int nOtherSize;
	int nReceiver = socket( AF_UNIX, SOCK_DGRAM, 0 );
	int nSender = socket( AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0 );
	int nThird = socket( AF_UNIX, SOCK_DGRAM, 0 );
	int nStream = socket( AF_UNIX, SOCK_STREAM, 0 );
	int nStatus = -1;
	int nResult;
	int nCount;
	pid_t nChild;

	printf( "sockets for datagrams: %d", nReceiver >= 0 && nSender >= 0 && nThird >= 0 );
	errno = 0;
	nResult = send( nSender, "x", 1, 0 );
	printf( " send to nobody: %d %s", nResult, strerror( errno ) );
	errno = 0;
	nResult = sendto( nSender, "x", 1, 0, ( struct sockaddr * )&sTo, nToSize );
	printf( ", to no such path: %d %s\n", nResult, strerror( errno ) );

	nResult = bind( nReceiver, ( struct sockaddr * )&sTo, nToSize );
	printf( " bind: %d", nResult );
	errno = 0;
	nResult = listen( nReceiver, 5 );
	printf( " listen: %d %s\n", nResult, strerror( errno ) );

	nResult = sendto( nSender, "no name", 7, 0, ( struct sockaddr * )&sTo, nToSize );
	nSize = sizeof( sFrom );
	memset( zText, 0, sizeof( zText ) );
	printf( " from a socket without a name: sendto %d", nResult );
	nResult = recvfrom( nReceiver, zText, sizeof( zText ) - 1, 0, ( struct sockaddr * )&sFrom, &nSize );
	printf( " recvfrom %d %s size of the address %d\n", nResult, zText, ( int )nSize );

	bind( nSender, ( struct sockaddr * )&sFromName, nFromNameSize );
	nResult = sendto( nSender, "name", 4, 0, ( struct sockaddr * )&sTo, nToSize );
	nSize = sizeof( sFrom );
	memset( &sFrom, 0, sizeof( sFrom ) );
	memset( zText, 0, sizeof( zText ) );
	printf( " from one with a name: sendto %d", nResult );
	nResult = recvfrom( nReceiver, zText, sizeof( zText ) - 1, 0, ( struct sockaddr * )&sFrom, &nSize );
	printf( " recvfrom %d %s the sender's address %d", nResult, zText, ( int )nSize == nFromNameSize && memcmp( &sFrom, &sFromName, nFromNameSize ) == 0 );
	nResult = sendto( nReceiver, "answer", 6, 0, ( struct sockaddr * )&sFrom, nSize );
	memset( zText, 0, sizeof( zText ) );
	printf( " answer: %d", nResult );
	nResult = recv( nSender, zText, sizeof( zText ) - 1, 0 );
	printf( " %d %s\n", nResult, zText );

	nResult = connect( nSender, ( struct sockaddr * )&sTo, nToSize );
	printf( " connect: %d", nResult );
	nResult = write( nSender, "connected", 9 );
	memset( zText, 0, sizeof( zText ) );
	printf( " write: %d", nResult );
	nResult = read( nReceiver, zText, sizeof( zText ) - 1 );
	printf( " read: %d %s", nResult, zText );
	nSize = sizeof( sFrom );
	memset( &sFrom, 0, sizeof( sFrom ) );
	nResult = getpeername( nSender, ( struct sockaddr * )&sFrom, &nSize );
	printf( " the other's name: %d %d", nResult, ( int )nSize == nToSize && memcmp( &sFrom, &sTo, nToSize ) == 0 );
	nSize = sizeof( sCred );
	memset( &sCred, 1, sizeof( sCred ) );
	nResult = getsockopt( nSender, SOL_SOCKET, SO_PEERCRED, &sCred, &nSize );
	printf( " who it is: %d %d %d %d\n", nResult, ( int )sCred.pid, ( int )sCred.uid, ( int )sCred.gid );

	/* a socket that has another one as its other end takes datagrams from that one only */
	nResult = connect( nReceiver, ( struct sockaddr * )&sFromName, nFromNameSize );
	printf( " connect back: %d", nResult );
	errno = 0;
	nResult = sendto( nThird, "x", 1, 0, ( struct sockaddr * )&sTo, nToSize );
	printf( " a third sends: %d %s", nResult, strerror( errno ) );
	errno = 0;
	nResult = connect( nThird, ( struct sockaddr * )&sTo, nToSize );
	printf( " connects: %d %s\n", nResult, strerror( errno ) );

	errno = 0;
	nResult = connect( nStream, ( struct sockaddr * )&sTo, nToSize );
	printf( " a stream socket connects to it: %d %s", nResult, strerror( errno ) );
	nOtherSize = abstract_address( &sOther, "stream" );
	bind( nStream, ( struct sockaddr * )&sOther, nOtherSize );
	errno = 0;
	nResult = sendto( nThird, "x", 1, 0, ( struct sockaddr * )&sOther, nOtherSize );
	printf( ", a datagram to a stream socket: %d %s\n", nResult, strerror( errno ) );
	close( nStream );

	memset( acBig, 0, sizeof( acBig ) );
	errno = 0;
	nResult = send( nSender, acBig, sizeof( acBig ), 0 );
	printf( " a datagram of %d bytes: %d %s", ( int )sizeof( acBig ), nResult, strerror( errno ) );
	nResult = send( nSender, acBig, 16384, 0 );
	printf( ", of 16384: %d", nResult );
	nResult = recv( nReceiver, acBig, sizeof( acBig ), 0 );
	printf( " %d\n", nResult );

	/* as many as the receiver holds; one more waits until there is room */
	for ( nCount = 0; nCount < 1000; ++nCount )
	{
		errno = 0;
		if ( send( nSender, &nCount, sizeof( nCount ), MSG_DONTWAIT ) < 0 )
		{
			break;
		}
	}
	printf( " the receiver holds %d: %s", nCount, strerror( errno ) );
	fflush( stdout );
	nChild = fork();
	if ( nChild == 0 )
	{
		_exit( ( send( nSender, &nCount, sizeof( nCount ), 0 ) == sizeof( nCount ) ) ? 0 : 20 );
	}
	for ( nCount = 0; nCount < 1000; ++nCount )
	{
		int nValue = -1;

		if ( nCount == 32 )
		{
			waitpid( nChild, &nStatus, 0 );
		}
		if ( recv( nReceiver, &nValue, sizeof( nValue ), ( nCount >= 32 ) ? MSG_DONTWAIT : 0 ) != sizeof( nValue ) || nValue != nCount )
		{
			break;
		}
	}
	printf( ", read in order: %d, the one that waited: status %d\n", nCount, WEXITSTATUS( nStatus ) );

	nResult = shutdown( nReceiver, SHUT_RD );
	printf( " shutdown: %d", nResult );
	nResult = recv( nReceiver, zText, sizeof( zText ), 0 );
	printf( " read: %d", nResult );
	errno = 0;
	nResult = send( nSender, "x", 1, 0 );
	printf( " send to it: %d %s signals %d\n", nResult, strerror( errno ), g_nPipeSignals );

	close( nReceiver );
	errno = 0;
	nResult = sendto( nThird, "x", 1, 0, ( struct sockaddr * )&sTo, nToSize );
	printf( " send to a closed one: %d %s\n", nResult, strerror( errno ) );
	unlink( GRAM_PATH );
	close( nSender );
	close( nThird );
}

/* Sends data and, along with it, open files. */
static int send_files( int nSocket, const char *pzData, const int *pnFiles, int nCount, int nType )
{
	union
	{
		struct cmsghdr sHeader;
		char acRoom[CMSG_SPACE( 8 * sizeof( int ) )];
	} uControl;
	struct iovec sVector = { ( void * )pzData, strlen( pzData ) };
	struct msghdr sMsg;

	memset( &sMsg, 0, sizeof( sMsg ) );
	memset( &uControl, 0, sizeof( uControl ) );
	sMsg.msg_iov = &sVector;
	sMsg.msg_iovlen = 1;
	sMsg.msg_control = &uControl;
	sMsg.msg_controllen = CMSG_SPACE( nCount * sizeof( int ) );
	uControl.sHeader.cmsg_len = CMSG_LEN( nCount * sizeof( int ) );
	uControl.sHeader.cmsg_level = SOL_SOCKET;
	uControl.sHeader.cmsg_type = nType;
	memcpy( CMSG_DATA( &uControl.sHeader ), pnFiles, nCount * sizeof( int ) );
	errno = 0;
	return ( sendmsg( nSocket, &sMsg, 0 ) );
}

/* Receives data and what files come along, with room for nRoom of them.
 * Prints what it got; gives the number of files.
 */
static int receive_files( int nSocket, int *pnFiles, int nRoom, int nFlags )
{
	union
	{
		struct cmsghdr sHeader;
		char acRoom[CMSG_SPACE( 8 * sizeof( int ) )];
	} uControl;
	char zText[32];
	struct iovec sVector = { zText, sizeof( zText ) - 1 };
	struct msghdr sMsg;
	int nCount = 0;
	int nResult;

	memset( &sMsg, 0, sizeof( sMsg ) );
	memset( &uControl, 0, sizeof( uControl ) );
	memset( zText, 0, sizeof( zText ) );
	sMsg.msg_iov = &sVector;
	sMsg.msg_iovlen = 1;
	sMsg.msg_control = &uControl;
	sMsg.msg_controllen = CMSG_LEN( nRoom * sizeof( int ) );
	errno = 0;
	nResult = recvmsg( nSocket, &sMsg, nFlags );
	if ( nResult >= 0 && sMsg.msg_controllen >= sizeof( struct cmsghdr ) && uControl.sHeader.cmsg_level == SOL_SOCKET && uControl.sHeader.cmsg_type == SCM_RIGHTS )
	{
		nCount = ( uControl.sHeader.cmsg_len - CMSG_LEN( 0 ) ) / sizeof( int );
		memcpy( pnFiles, CMSG_DATA( &uControl.sHeader ), nCount * sizeof( int ) );
	}
	printf( "%d %s files %d cut short %d", nResult, nResult < 0 ? strerror( errno ) : zText, nCount, ( sMsg.msg_flags & MSG_CTRUNC ) != 0 );
	return ( nCount );
}

/* Whether nobody can write to a pipe any more. */
static int pipe_ended( int nReadEnd )
{
	char cByte;

	fcntl( nReadEnd, F_SETFL, O_NONBLOCK );
	return ( read( nReadEnd, &cByte, 1 ) == 0 );
}

static void passing_files( void )
{
	struct stat sStat;
	char zText[32];
	int anSockets[2];
	int anGrams[2];
	int anPipe[2];
	int anOther[2];
	int anSend[2];
	int anGot[8];
	int nStatus = -1;
	int nResult;
	int nCount;
	int nFile;
	pid_t nChild;

	socketpair( AF_UNIX, SOCK_STREAM, 0, anSockets );
	pipe( anPipe );
	nResult = send_files( anSockets[0], "pipe", &anPipe[1], 1, SCM_RIGHTS );
	printf( "an open file sent along: %d, received: ", nResult );
	memset( anGot, -1, sizeof( anGot ) );
	nCount = receive_files( anSockets[1], anGot, 4, MSG_CMSG_CLOEXEC );
	memset( zText, 0, sizeof( zText ) );
	nResult = write( anGot[0], "through", 7 );
	printf( "\n another number %d close-on-exec %d write to it: %d", nCount == 1 && anGot[0] != anPipe[1], fcntl( anGot[0], F_GETFD ) == FD_CLOEXEC, nResult );
	nResult = read( anPipe[0], zText, sizeof( zText ) - 1 );
	printf( " read from the pipe: %d %s\n", nResult, zText );
	close( anGot[0] );

	/* two messages with a file each: one read gives the files of one */
	pipe( anOther );
	send_files( anSockets[0], "one", &anPipe[1], 1, SCM_RIGHTS );
	send_files( anSockets[0], "two", &anOther[1], 1, SCM_RIGHTS );
	write( anSockets[0], "three", 5 );
	printf( " two messages with a file each: " );
	nCount = receive_files( anSockets[1], anGot, 4, MSG_PEEK );
	printf( " (peek), " );
	nCount = receive_files( anSockets[1], anGot, 4, 0 );
	close( anGot[0] );
	printf( ", " );
	nCount = receive_files( anSockets[1], &anGot[1], 4, 0 );
	fstat( anGot[1], &sStat );
	printf( " a pipe %d\n", nCount == 1 && S_ISFIFO( sStat.st_mode ) );
	close( anGot[1] );

	/* files nobody takes are closed */
	anSend[0] = anPipe[1];
	anSend[1] = anOther[1];
	nResult = send_files( anSockets[0], "both", anSend, 2, SCM_RIGHTS );
	printf( " two files: %d, room for one: ", nResult );
	nCount = receive_files( anSockets[1], anGot, 1, 0 );
	close( anOther[1] );
	printf( ", the other is closed %d\n", pipe_ended( anOther[0] ) );
	close( anGot[0] );
	send_files( anSockets[0], "read", &anPipe[1], 1, SCM_RIGHTS );
	close( anPipe[1] );
	memset( zText, 0, sizeof( zText ) );
	nResult = read( anSockets[1], zText, sizeof( zText ) - 1 );
	printf( " a file read with read(): %d %s, it is closed %d\n", nResult, zText, pipe_ended( anPipe[0] ) );
	close( anPipe[0] );
	close( anOther[0] );

	pipe( anPipe );
	send_files( anSockets[0], "lost", &anPipe[1], 1, SCM_RIGHTS );
	close( anPipe[1] );
	printf( " a file on its way" );
	printf( " is open %d", pipe_ended( anPipe[0] ) == 0 );
	close( anSockets[1] );
	printf( ", and closed with the socket %d\n", pipe_ended( anPipe[0] ) );
	close( anSockets[0] );
	close( anPipe[0] );

	/* from another process, with a datagram */
	socketpair( AF_UNIX, SOCK_DGRAM, 0, anGrams );
	fflush( stdout );
	nChild = fork();
	if ( nChild == 0 )
	{
		nFile = open( "/tmp/passed", O_RDWR | O_CREAT, 0600 );
		if ( write( nFile, "from the child", 14 ) != 14 )
		{
			_exit( 30 );
		}
		_exit( ( send_files( anGrams[0], "file", &nFile, 1, SCM_RIGHTS ) == 4 ) ? 0 : 31 );
	}
	waitpid( nChild, &nStatus, 0 );
	printf( " from another process, with a datagram: status %d, ", WEXITSTATUS( nStatus ) );
	anGot[0] = -1;
	nCount = receive_files( anGrams[1], anGot, 4, 0 );
	memset( zText, 0, sizeof( zText ) );
	nResult = pread( anGot[0], zText, sizeof( zText ) - 1, 0 );
	printf( "\n read from it: %d %s\n", nResult, zText );
	close( anGot[0] );
	unlink( "/tmp/passed" );

	nFile = 999;
	nResult = send_files( anGrams[0], "x", &nFile, 1, SCM_RIGHTS );
	printf( " a file that is not open: %d %s", nResult, strerror( errno ) );
	nFile = 1;
	nResult = send_files( anGrams[0], "x", &nFile, 1, SCM_CREDENTIALS );
	printf( ", something else than files: %d %s", nResult, strerror( errno ) );
	close( anGrams[0] );
	close( anGrams[1] );
	nResult = socket( AF_INET, SOCK_DGRAM, 0 );
	nCount = send_files( nResult, "x", &nFile, 1, SCM_RIGHTS );
	printf( ", on an internet socket: %d %s\n", nCount, strerror( errno ) );
	close( nResult );
}

/* What if_nametoindex() and if_indextoname() of the C library ask. */
static void interface_numbers( void )
{
	struct ifreq sRequest;
	char zName[IF_NAMESIZE] = "";
	int nSocket = socket( AF_UNIX, SOCK_STREAM, 0 );
	int nResult;

	printf( "if_nametoindex: %u", if_nametoindex( "loopback" ) );
	printf( " if_indextoname: %s\n", if_indextoname( 1, zName ) != NULL ? zName : "none" );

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
	datagram_pair();
	datagrams();
	passing_files();
	interface_numbers();
	printf( "done\n" );
	return ( 0 );
}
