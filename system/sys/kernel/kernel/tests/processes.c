/*
 * The third program for the Linux-shaped system calls, run by
 * processes_test: fork, execve, waiting for a child, and a pipe.
 *
 * The parent starts this program again as "child", with the child's standard
 * output on a pipe, and then starts a program of the released system, which
 * uses the old calls.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static int child( int argc, char **argv )
{
	printf( "child: parent %s, PROCESSES_TEST=%s\n", ( argc > 2 && getppid() == atoi( argv[2] ) ) ? "ok" : "wrong", getenv( "PROCESSES_TEST" ) );
	return 42;
}

/* Waits for hChild and prints how it ended. */
static int wait_for( const char *pzName, pid_t hChild )
{
	int nStatus = -1;
	pid_t hPid = waitpid( hChild, &nStatus, 0 );

	if ( hPid != hChild )
	{
		printf( "waitpid failed: %d %s\n", ( int )hPid, strerror( errno ) );
		return 1;
	}
	printf( "%s: exited %d status %d\n", pzName, WIFEXITED( nStatus ), WEXITSTATUS( nStatus ) );
	return 0;
}

int main( int argc, char **argv )
{
	char zPid[16];
	char zText[128];
	char *apzChild[] = { argv[0], "child", zPid, NULL };
	char *apzOld[] = { "/bin/echo", "old program", NULL };
	int anPipe[2];
	int nLength = 0;
	int nBytes;
	pid_t hChild;

	if ( argc > 1 && strcmp( argv[1], "child" ) == 0 )
	{
		return child( argc, argv );
	}
	sprintf( zPid, "%d", ( int )getpid() );
	setenv( "PROCESSES_TEST", "yes", 1 );

	/* a child that runs this program, writing into a pipe */
	if ( pipe( anPipe ) != 0 )
	{
		printf( "pipe failed: %s\n", strerror( errno ) );
		return 1;
	}
	fflush( stdout );
	hChild = fork();
	if ( hChild < 0 )
	{
		printf( "fork failed: %s\n", strerror( errno ) );
		return 1;
	}
	if ( hChild == 0 )
	{
		close( anPipe[0] );
		dup2( anPipe[1], 1 );
		close( anPipe[1] );
		execve( argv[0], apzChild, environ );
		_exit( 99 );
	}
	close( anPipe[1] );
	while ( nLength < ( int )sizeof( zText ) - 1 && ( nBytes = read( anPipe[0], zText + nLength, sizeof( zText ) - 1 - nLength ) ) > 0 )
	{
		nLength += nBytes;
	}
	close( anPipe[0] );
	zText[nLength] = 0;
	printf( "pipe: %s", zText );
	if ( wait_for( "child", hChild ) != 0 )
	{
		return 1;
	}

	/* a child that does not run another program */
	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		printf( "fork: child runs\n" );
		fflush( stdout );
		_exit( 3 );
	}
	if ( hChild < 0 || wait_for( "fork", hChild ) != 0 )
	{
		return 1;
	}

	/* a program of the released system */
	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		execve( apzOld[0], apzOld, environ );
		_exit( 99 );
	}
	if ( hChild < 0 || wait_for( "old", hChild ) != 0 )
	{
		return 1;
	}

	/* a program that does not exist, and no child left to wait for */
	execve( "/test/missing", apzOld, environ );
	printf( "missing: %s\n", strerror( errno ) );
	hChild = waitpid( -1, NULL, WNOHANG );
	printf( "no child: %d %s\n", ( int )hChild, strerror( errno ) );
	return 0;
}
