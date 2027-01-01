/*
 * Run by poll_test: select, pselect, poll and ppoll of the Linux
 * system calls, on a pipe, on a pseudo terminal, with a time limit and
 * with a signal.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_nSignal;

static void handler( int nSignal )
{
	g_nSignal = nSignal;
}

static long milliseconds( void )
{
	struct timespec sNow;

	clock_gettime( CLOCK_MONOTONIC, &sNow );
	return sNow.tv_sec * 1000 + sNow.tv_nsec / 1000000;
}

/* select() for reading on one file, with a time limit in milliseconds */
static int readable( int nFile, int nMilliSeconds )
{
	struct timeval sTime = { nMilliSeconds / 1000, nMilliSeconds % 1000 * 1000 };
	fd_set sSet;
	int nResult;

	FD_ZERO( &sSet );
	FD_SET( nFile, &sSet );
	nResult = select( nFile + 1, &sSet, NULL, NULL, &sTime );
	return ( nResult == 1 && !FD_ISSET( nFile, &sSet ) ) ? -2 : nResult;
}

int main( void )
{
	struct pollfd asFds[3];
	struct timespec sTime;
	sigset_t sBlocked;
	sigset_t sNone;
	sigset_t sNow;
	fd_set sRead;
	fd_set sWrite;
	int anPipe[2];
	int nMaster;
	int nSlave;
	int nResult;
	long nStart;
	pid_t hChild;

	if ( pipe( anPipe ) != 0 )
	{
		printf( "pipe failed: %s\n", strerror( errno ) );
		return 1;
	}

	printf( "select\n" );
	printf( "  empty pipe: %d\n", readable( anPipe[0], 0 ) );
	write( anPipe[1], "x", 1 );
	printf( "  pipe with a byte: %d\n", readable( anPipe[0], 0 ) );
	FD_ZERO( &sRead );
	FD_ZERO( &sWrite );
	FD_SET( anPipe[0], &sRead );
	FD_SET( anPipe[1], &sWrite );
	nResult = select( anPipe[1] + 1, &sRead, &sWrite, NULL, NULL );
	printf( "  both ends: %d, read %d, write %d\n", nResult, FD_ISSET( anPipe[0], &sRead ) != 0, FD_ISSET( anPipe[1], &sWrite ) != 0 );
	read( anPipe[0], &nResult, 1 );
	nStart = milliseconds();
	nResult = readable( anPipe[0], 300 );
	printf( "  time limit: %d, waited %s\n", nResult, ( milliseconds() - nStart >= 290 ) ? "yes" : "no" );
	FD_ZERO( &sRead );
	FD_SET( 200, &sRead );
	nResult = select( 201, &sRead, NULL, NULL, NULL );
	printf( "  a file that is not open: %d %s\n", nResult, ( nResult < 0 ) ? strerror( errno ) : "" );

	printf( "poll\n" );
	asFds[0].fd = anPipe[0];
	asFds[0].events = POLLIN;
	asFds[1].fd = anPipe[1];
	asFds[1].events = POLLOUT;
	asFds[2].fd = 200;
	asFds[2].events = POLLIN;
	nResult = poll( asFds, 2, 0 );
	printf( "  empty pipe: %d, read %x, write %x\n", nResult, asFds[0].revents, asFds[1].revents );
	write( anPipe[1], "x", 1 );
	nResult = poll( asFds, 3, -1 );
	printf( "  pipe with a byte: %d, read %x, write %x, not open %x\n", nResult, asFds[0].revents, asFds[1].revents, asFds[2].revents );
	read( anPipe[0], &nResult, 1 );
	asFds[2].fd = -1;
	nStart = milliseconds();
	nResult = poll( asFds, 1, 300 );
	printf( "  time limit: %d, waited %s\n", nResult, ( milliseconds() - nStart >= 290 ) ? "yes" : "no" );
	nStart = milliseconds();
	nResult = poll( NULL, 0, 200 );
	printf( "  no files: %d, waited %s\n", nResult, ( milliseconds() - nStart >= 190 ) ? "yes" : "no" );

	printf( "waiting for another process\n" );
	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		poll( NULL, 0, 300 );
		write( anPipe[1], "y", 1 );
		_exit( 0 );
	}
	nStart = milliseconds();
	nResult = poll( asFds, 1, -1 );
	printf( "  poll: %d, read %x, waited %s\n", nResult, asFds[0].revents, ( milliseconds() - nStart >= 250 ) ? "yes" : "no" );
	read( anPipe[0], &nResult, 1 );
	waitpid( hChild, NULL, 0 );

	printf( "with a signal mask\n" );
	signal( SIGUSR1, handler );
	sigemptyset( &sNone );
	sigemptyset( &sBlocked );
	sigaddset( &sBlocked, SIGUSR1 );
	sigprocmask( SIG_BLOCK, &sBlocked, NULL );
	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		poll( NULL, 0, 300 );
		kill( getppid(), SIGUSR1 );
		poll( NULL, 0, 300 );
		kill( getppid(), SIGUSR1 );
		_exit( 0 );
	}
	FD_ZERO( &sRead );
	FD_SET( anPipe[0], &sRead );
	nResult = pselect( anPipe[0] + 1, &sRead, NULL, NULL, NULL, &sNone );
	sigprocmask( SIG_BLOCK, NULL, &sNow );
	printf( "  pselect: %d %s, signal %d, blocked again %d\n", nResult, ( nResult < 0 ) ? strerror( errno ) : "", ( int )g_nSignal, sigismember( &sNow, SIGUSR1 ) );
	g_nSignal = 0;
	nResult = ppoll( asFds, 1, NULL, &sNone );
	sigprocmask( SIG_BLOCK, NULL, &sNow );
	printf( "  ppoll: %d %s, signal %d, blocked again %d\n", nResult, ( nResult < 0 ) ? strerror( errno ) : "", ( int )g_nSignal, sigismember( &sNow, SIGUSR1 ) );
	waitpid( hChild, NULL, 0 );
	sTime.tv_sec = 0;
	sTime.tv_nsec = 200000000;
	nStart = milliseconds();
	nResult = ppoll( asFds, 1, &sTime, NULL );
	printf( "  ppoll time limit: %d, waited %s\n", nResult, ( milliseconds() - nStart >= 190 ) ? "yes" : "no" );
	nStart = milliseconds();
	nResult = pselect( 0, NULL, NULL, NULL, &sTime, NULL );
	printf( "  pselect time limit: %d, waited %s\n", nResult, ( milliseconds() - nStart >= 190 ) ? "yes" : "no" );

	/* A finite wait must still check ready descriptors at expiry.
	 * Validate boundaries without imposing a maximum response time. */
	sTime.tv_nsec = 1;
	write( anPipe[1], "z", 1 );
	nResult = ppoll( asFds, 1, &sTime, NULL );
	printf( "  tiny wait ready: %d, read %d\n", nResult, !!( asFds[0].revents & POLLIN ) );
	read( anPipe[0], &nResult, 1 );
	sTime.tv_nsec = 0;
	printf( "  zero wait empty: %d\n", ppoll( asFds, 1, &sTime, NULL ) );
	sTime.tv_nsec = 1000000000;
	nResult = ppoll( NULL, 0, &sTime, NULL );
	printf( "  invalid ppoll: %d\n", nResult == -1 && errno == EINVAL );
	nResult = pselect( 0, NULL, NULL, NULL, &sTime, NULL );
	printf( "  invalid pselect: %d\n", nResult == -1 && errno == EINVAL );

	/* Interrupt a finite wait with a pending, temporarily unmasked signal. */
	kill( getpid(), SIGUSR1 );
	sTime.tv_sec = 2;
	sTime.tv_nsec = 0;
	g_nSignal = 0;
	nResult = ppoll( asFds, 1, &sTime, &sNone );
	printf( "  finite interrupt: %d\n", nResult == -1 && errno == EINTR && g_nSignal == SIGUSR1 );

	printf( "pseudo terminal\n" );
	nMaster = open( "/dev/pty/mst/poll_test", O_RDWR | O_CREAT | O_NONBLOCK, 0600 );
	nSlave = open( "/dev/pty/slv/poll_test", O_RDWR | O_NONBLOCK | O_NOCTTY );
	if ( nMaster < 0 || nSlave < 0 )
	{
		printf( "open failed: %d %d %s\n", nMaster, nSlave, strerror( errno ) );
		return 1;
	}
	printf( "  nothing typed: %d\n", readable( nSlave, 0 ) );
	write( nMaster, "ab", 2 );
	printf( "  half a line: %d, its echo: %d\n", readable( nSlave, 0 ), readable( nMaster, 0 ) );
	write( nMaster, "\n", 1 );
	printf( "  a line: %d\n", readable( nSlave, 0 ) );
	asFds[0].fd = nSlave;
	asFds[0].events = POLLIN | POLLOUT;
	asFds[1].fd = nMaster;
	asFds[1].events = POLLIN | POLLOUT;
	nResult = poll( asFds, 2, 0 );
	printf( "  poll: %d, slave %x, master %x\n", nResult, asFds[0].revents, asFds[1].revents );
	return 0;
}
