/*
 * How a TCP connection ends on the loopback interface. What was sent before
 * the end has to arrive, and then read() says 0, whichever side ends first
 * and however late the reader comes.
 */
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

/* longer than the kernel keeps a connection that has ended (TCP_TWOMSL) */
#define LATE		22
/* each keeps its 32 KB send buffer for that time */
#define CONNECTIONS	5000

static struct sockaddr_in g_sAddress;
static int g_nListen;

static char byte_at( int nPos )
{
	return ( 'a' + nPos % 23 );
}

static int connected( void )
{
	int nFile = socket( AF_INET, SOCK_STREAM, 0 );

	if ( connect( nFile, ( struct sockaddr * )&g_sAddress, sizeof( g_sAddress ) ) < 0 )
	{
		printf( "connect: %s\n", strerror( errno ) );
		_exit( 1 );
	}
	return ( nFile );
}

static void send_all( int nFile, int nSize )
{
	char zBuffer[4096];
	int nSent = 0;

	while ( nSent < nSize )
	{
		int nPart = nSize - nSent < ( int )sizeof( zBuffer ) ? nSize - nSent : ( int )sizeof( zBuffer );
		int i;

		for ( i = 0; i < nPart; ++i )
		{
			zBuffer[i] = byte_at( nSent + i );
		}
		nPart = send( nFile, zBuffer, nPart, MSG_NOSIGNAL );
		if ( nPart <= 0 )
		{
			break;
		}
		nSent += nPart;
	}
}

/* Reads to the end. Returns whether nSize bytes came, the right ones, and
 * then the end; if not, or if bSay, says what came. */
static int all_came( const char *pzName, int nFile, int nSize, int bSay )
{
	struct pollfd sPoll = { .fd = nFile, .events = POLLIN };
	char zBuffer[1000];
	int nGot = 0;
	int nWrong = 0;
	int nPart;
	int i;

	for ( ;; )
	{
		if ( poll( &sPoll, 1, 10000 ) == 0 )
		{
			printf( "%s: %d of %d bytes, and then nothing more\n", pzName, nGot, nSize );
			return ( 0 );
		}
		nPart = read( nFile, zBuffer, sizeof( zBuffer ) );
		if ( nPart <= 0 )
		{
			break;
		}
		for ( i = 0; i < nPart; ++i )
		{
			nWrong += ( zBuffer[i] != byte_at( nGot + i ) );
		}
		nGot += nPart;
	}
	if ( bSay || nPart < 0 || nGot != nSize || nWrong > 0 )
	{
		printf( "%s: %d of %d bytes, %d wrong, then %s\n", pzName, nGot, nSize, nWrong,
			nPart == 0 ? "the end" : strerror( errno ) );
	}
	return ( nPart == 0 && nGot == nSize && nWrong == 0 );
}

/* A server for one connection. It reads to the client's end first if
 * bWait, sends nSize bytes and closes. What the client does not read stays
 * in the buffers of the two sockets, 32 KB each. */
static pid_t server( int nSize, int bWait )
{
	pid_t hChild = fork();

	if ( hChild == 0 )
	{
		int nFile = accept( g_nListen, NULL, NULL );
		char zBuffer[100];

		while ( bWait && read( nFile, zBuffer, sizeof( zBuffer ) ) > 0 )
			;
		send_all( nFile, nSize );
		shutdown( nFile, SHUT_WR );
		close( nFile );
		_exit( 0 );
	}
	return ( hChild );
}

/* The server answers once the client has sent everything. */
static void answer_after_the_end( int nSize )
{
	int nFile;
	pid_t hServer = server( nSize, 1 );

	nFile = connected();
	send( nFile, "question", 8, MSG_NOSIGNAL );
	shutdown( nFile, SHUT_WR );
	all_came( "answered after the end", nFile, nSize, 1 );
	close( nFile );
	waitpid( hServer, NULL, 0 );
}

/* The server has sent its answer and closed before the client says that it
 * is done, and the client reads only then. */
static void answer_before_the_end( const char *pzName, int nSize )
{
	int nFile;
	pid_t hServer = server( nSize, 0 );

	nFile = connected();
	waitpid( hServer, NULL, 0 );
	shutdown( nFile, SHUT_WR );
	usleep( 200000 );
	all_came( pzName, nFile, nSize, 1 );
	close( nFile );
}

/* The reader comes when the kernel has long forgotten the connection. */
static pid_t late_reader( int nSize )
{
	int nFile;
	pid_t hServer = server( nSize, 1 );
	pid_t hReader;

	nFile = connected();
	shutdown( nFile, SHUT_WR );
	waitpid( hServer, NULL, 0 );
	hReader = fork();
	if ( hReader == 0 )
	{
		sleep( LATE );
		_exit( all_came( "late", nFile, nSize, 0 ) ? 0 : 1 );
	}
	close( nFile );
	return ( hReader );
}

/* Again and again, while the late reader sleeps: the two ends close shortly
 * after each other. Returns the late reader's status. */
static int many( pid_t hLate )
{
	pid_t hServer = fork();
	pid_t hDone = 0;
	int nStatus = -1;
	int nCount = 0;
	int nGood = 0;

	if ( hServer == 0 )
	{
		for ( ;; )
		{
			int nFile = accept( g_nListen, NULL, NULL );
			char zBuffer[100];

			recv( nFile, zBuffer, 5, 0 );
			send_all( nFile, 5 );
			while ( read( nFile, zBuffer, sizeof( zBuffer ) ) > 0 )
				;
			close( nFile );
		}
	}
	while ( nCount < CONNECTIONS && ( hDone = waitpid( hLate, &nStatus, WNOHANG ) ) == 0 )
	{
		int nFile = connected();
		char zBuffer[5];

		send( nFile, "hello", 5, MSG_NOSIGNAL );
		recv( nFile, zBuffer, 5, 0 );
		send( nFile, "goodbye", 7, MSG_NOSIGNAL );
		shutdown( nFile, SHUT_WR );
		nGood += all_came( "one of many", nFile, 0, 0 );
		nCount++;
		close( nFile );
	}
	kill( hServer, SIGKILL );
	waitpid( hServer, NULL, 0 );
	if ( nCount > 0 && nGood == nCount )
	{
		printf( "many: all ended well\n" );
	}
	else
	{
		printf( "many: %d of %d ended well\n", nGood, nCount );
	}
	if ( hDone == 0 )
	{
		waitpid( hLate, &nStatus, 0 );
	}
	return ( WEXITSTATUS( nStatus ) );
}

int main( void )
{
	socklen_t nSize = sizeof( g_sAddress );
	pid_t hLate;

	setvbuf( stdout, NULL, _IONBF, 0 );
	g_sAddress.sin_family = AF_INET;
	g_sAddress.sin_addr.s_addr = htonl( INADDR_LOOPBACK );
	g_nListen = socket( AF_INET, SOCK_STREAM, 0 );
	bind( g_nListen, ( struct sockaddr * )&g_sAddress, sizeof( g_sAddress ) );
	listen( g_nListen, 5 );
	getsockname( g_nListen, ( struct sockaddr * )&g_sAddress, &nSize );

	hLate = late_reader( 60000 );
	answer_after_the_end( 200000 );
	answer_before_the_end( "answered before the end", 3000 );
	answer_before_the_end( "both ends at once", 60000 );
	printf( "late reader: status %d\n", many( hLate ) );
	printf( "done\n" );
	return ( 0 );
}
