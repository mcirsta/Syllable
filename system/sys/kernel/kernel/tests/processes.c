/*
 * The third program for the Linux system calls, run by
 * processes_test: fork, execve, waiting for a child, and pipes.
 *
 * The kernel also clears away the children of a parent that ignores SIGCHLD,
 * while that parent makes no system call.
 *
 * The parent starts this program again as "child", with the child's standard
 * output on a pipe, and then starts a program of the system that is linked
 * with libc.so.
 *
 * It also writes scripts, files that begin with "#!" and the program that
 * they are for, and starts them.
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <time.h>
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

#define IGNORED	10

/* The children end while the parent runs outside the kernel, so that an
 * interrupt is what finds their signals. */
static void ignored_children( void )
{
	static volatile unsigned nSpin;
	struct timespec sTime;
	pid_t ahChildren[IGNORED];
	long nEnd;
	int nLeft = 0;
	int i;

	signal( SIGCHLD, SIG_IGN );
	for ( i = 0; i < IGNORED; ++i )
	{
		ahChildren[i] = fork();
		if ( ahChildren[i] == 0 )
		{
			usleep( 20000 );
			_exit( 0 );
		}
		clock_gettime( CLOCK_MONOTONIC, &sTime );
		nEnd = sTime.tv_sec * 1000 + sTime.tv_nsec / 1000000 + 100;
		do
		{
			unsigned n;

			for ( n = 0; n < 10000000; ++n )
			{
				nSpin++;
			}
			clock_gettime( CLOCK_MONOTONIC, &sTime );
		} while ( sTime.tv_sec * 1000 + sTime.tv_nsec / 1000000 < nEnd );
	}
	for ( i = 0; i < IGNORED; ++i )
	{
		nLeft += ahChildren[i] < 0 || kill( ahChildren[i], 0 ) == 0;
	}
	signal( SIGCHLD, SIG_DFL );
	printf( "ignored children: %d left\n", nLeft );
}

static void nothing( int nSignal )
{
}

/* What a read or a write of a pipe returns when it cannot have or give all. */
static void pipes( void )
{
	static char acBuffer[3 * 4096];
	struct itimerval sTimer = { { 0, 50000 }, { 0, 50000 } };
	struct sigaction sAction = { .sa_handler = nothing };
	char acFirst[10];
	char acSecond[10];
	struct iovec asParts[2] = { { acFirst, 10 }, { acSecond, 10 } };
	int anPipe[2];
	int nResult;

	pipe( anPipe );
	printf( "pipes: read nothing %d", ( int )read( anPipe[0], acBuffer, 0 ) );
	write( anPipe[1], "0123456789", 10 );
	printf( ", two parts of which one is there %d", ( int )readv( anPipe[0], asParts, 2 ) );

	/* a signal that comes when the pipe is full */
	sigaction( SIGALRM, &sAction, NULL );
	setitimer( ITIMER_REAL, &sTimer, NULL );
	nResult = write( anPipe[1], acBuffer, sizeof( acBuffer ) );
	printf( ", write until a signal comes %d", nResult );
	nResult = write( anPipe[1], acBuffer, 1 );
	printf( " and then %d %s", nResult, strerror( errno ) );
	memset( &sTimer, 0, sizeof( sTimer ) );
	setitimer( ITIMER_REAL, &sTimer, NULL );
	fcntl( anPipe[0], F_SETFL, O_NONBLOCK );
	printf( ", read %d", ( int )read( anPipe[0], acBuffer, sizeof( acBuffer ) ) );
	printf( " and then %d\n", ( int )read( anPipe[0], acBuffer, sizeof( acBuffer ) ) );
	close( anPipe[0] );
	close( anPipe[1] );
}

/* What a script is for: shows what it was given */
static int script( char **argv )
{
	while ( *++argv != NULL )
	{
		printf( "[%s]", *argv );
	}
	printf( "\n" );
	return 0;
}

/* Writes a script that begins with "#!" and this line, and starts it */
static void run_script( const char *pzPath, const char *pzStart, const char *pzLine )
{
	char *apzArgs[] = { "name", "first second", "third", NULL };
	int nFile = open( pzPath, O_WRONLY | O_CREAT | O_TRUNC, 0755 );
	pid_t hChild;

	dprintf( nFile, "%s%s\nwhat follows\n", pzStart, pzLine );
	close( nFile );
	printf( "%s: ", pzPath );
	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		execve( pzPath, apzArgs, environ );
		printf( "%s\n", strerror( errno ) );
		exit( 1 );
	}
	waitpid( hChild, NULL, 0 );
}

static void scripts( const char *pzSelf )
{
	char zLine[300];

	snprintf( zLine, sizeof( zLine ), "%s", pzSelf );
	run_script( "/tmp/plain", "#!", zLine );
	snprintf( zLine, sizeof( zLine ), "%s  args and more \t", pzSelf );
	run_script( "/tmp/script", "#! ", zLine );
	run_script( "/tmp/of_script", "#!", "/tmp/script" );
	run_script( "/tmp/itself", "#!", "/tmp/itself" );
	run_script( "/tmp/of_missing", "#!", "/tmp/missing" );
	run_script( "/tmp/nothing", "#!", " \t" );
	run_script( "/tmp/text", "", "echo hello" );
	memset( zLine, 'x', sizeof( zLine ) - 1 );
	zLine[sizeof( zLine ) - 1] = '\0';
	run_script( "/tmp/long", "#!", zLine );
}

int main( int argc, char **argv )
{
	char zPid[16];
	char zText[128];
	char *apzChild[] = { argv[0], "child", zPid, NULL };
	char *apzEcho[] = { "/bin/echo", "another program", NULL };
	int anPipe[2];
	int nLength = 0;
	int nBytes;
	pid_t hChild;

	if ( argc > 1 && strcmp( argv[1], "child" ) == 0 )
	{
		return child( argc, argv );
	}
	if ( argc > 1 && ( strncmp( argv[1], "/tmp/", 5 ) == 0 || strncmp( argv[1], "args", 4 ) == 0 ) )
	{
		return script( argv );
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

	/* a program of the system */
	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		execve( apzEcho[0], apzEcho, environ );
		_exit( 99 );
	}
	if ( hChild < 0 || wait_for( "echo", hChild ) != 0 )
	{
		return 1;
	}

	scripts( argv[0] );

	/* a program that does not exist, and no child left to wait for */
	execve( "/test/missing", apzEcho, environ );
	printf( "missing: %s\n", strerror( errno ) );
	hChild = waitpid( -1, NULL, WNOHANG );
	printf( "no child: %d %s\n", ( int )hChild, strerror( errno ) );
	pipes();
	ignored_children();
	return 0;
}
