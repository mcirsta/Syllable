/*
 * A signal that is sent just as its target goes to sleep in a system call.
 *
 * A child tells its parent that it is there and goes to wait for what never
 * comes: for a datagram, for a byte of a pipe, for a line of the kernel's log,
 * or for a long time to pass.
 * The parent kills it a moment later, at 0 to 199 microseconds that go
 * round, so that some of the signals come while the child is on its way to sleep.
 * A signal that woke nobody then left the child waiting for good, and its
 * parent with it.
 */
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/klog.h>
#include <sys/socket.h>
#include <sys/wait.h>

#define ROUNDS	200
#define DELAYS	200		/* microseconds */
#define LIMIT	1500000		/* microseconds for a killed child to go */

enum { DATAGRAM, PIPE, LOG, SLEEP, WAITS };

static const char *g_apzNames[WAITS] = { "a datagram", "a pipe", "the kernel's log", "a sleep" };
static int g_nSocket;		/* the child's */
static int g_nParent;
static struct sockaddr_in g_sChild;
static struct sockaddr_in g_sParent;
static int g_anEmpty[2];	/* nobody writes to it */

static long long now( void )
{
	struct timespec sTime;

	clock_gettime( CLOCK_MONOTONIC, &sTime );
	return ( sTime.tv_sec * 1000000LL + sTime.tv_nsec / 1000 );
}

static void wait_for_nothing( int nWait )
{
	struct timespec sTime = { 60, 0 };
	char acLog[1024];
	char nByte;

	switch ( nWait )
	{
	case DATAGRAM:
		recv( g_nSocket, &nByte, 1, 0 );
		break;
	case PIPE:
		read( g_anEmpty[0], &nByte, 1 );
		break;
	case LOG:
		while ( klogctl( 2, acLog, sizeof( acLog ) ) >= 0 )	/* SYSLOG_ACTION_READ */
			;
		break;
	case SLEEP:
		nanosleep( &sTime, NULL );
		break;
	}
}

/* Returns 1 when the killed child is gone in time */
static int kill_one( int nWait, int nDelay )
{
	long long nEnd;
	int nStatus;
	pid_t hChild = fork();
	char nByte = 0;

	if ( hChild < 0 )
	{
		perror( "fork" );
		return ( 0 );
	}
	if ( hChild == 0 )
	{
		/* a datagram is taken first: the page faults of it do not come
		   in the wait that counts */
		recv( g_nSocket, &nByte, 1, 0 );
		sendto( g_nSocket, &nByte, 1, 0, ( struct sockaddr * )&g_sParent, sizeof( g_sParent ) );
		wait_for_nothing( nWait );
		_exit( 1 );
	}
	sendto( g_nParent, &nByte, 1, 0, ( struct sockaddr * )&g_sChild, sizeof( g_sChild ) );
	recv( g_nParent, &nByte, 1, 0 );
	for ( nEnd = now() + nDelay; now() < nEnd; )
		;
	kill( hChild, SIGKILL );
	for ( nEnd = now() + LIMIT; waitpid( hChild, &nStatus, WNOHANG ) == 0; )
	{
		if ( now() > nEnd )
		{
			kill( hChild, SIGKILL );
			waitpid( hChild, &nStatus, 0 );
			return ( 0 );
		}
		usleep( 1000 );
	}
	return ( WIFSIGNALED( nStatus ) && WTERMSIG( nStatus ) == SIGKILL );
}

/* A socket on this port of the loopback interface */
static int bound_socket( struct sockaddr_in *psAddress, int nPort )
{
	int nSocket = socket( AF_INET, SOCK_DGRAM, 0 );

	memset( psAddress, 0, sizeof( *psAddress ) );
	psAddress->sin_family = AF_INET;
	psAddress->sin_port = htons( nPort );
	psAddress->sin_addr.s_addr = htonl( INADDR_LOOPBACK );
	if ( nSocket >= 0 && bind( nSocket, ( struct sockaddr * )psAddress, sizeof( *psAddress ) ) < 0 )
	{
		return ( -1 );
	}
	return ( nSocket );
}

int main( void )
{
	int nWait;
	int i;

	g_nSocket = bound_socket( &g_sChild, 5000 );
	g_nParent = bound_socket( &g_sParent, 5001 );
	if ( pipe( g_anEmpty ) < 0 || g_nSocket < 0 || g_nParent < 0 )
	{
		perror( "pipe or socket" );
		return ( 1 );
	}
	for ( nWait = 0; nWait < WAITS; ++nWait )
	{
		int nStuck = 0;

		for ( i = 0; i < ROUNDS && nStuck < 5; ++i )
		{
			nStuck += !kill_one( nWait, i % DELAYS );
		}
		printf( "%s: %d of the killed children stayed\n", g_apzNames[nWait], nStuck );
		fflush( stdout );
	}
	return ( 0 );
}
