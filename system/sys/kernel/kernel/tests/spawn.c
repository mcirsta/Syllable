/*
 * Test program for the Linux-shaped system calls, built against musl:
 * starting programs with posix_spawn(), system(), popen() and vfork().
 * musl makes the first three with clone(), which gives a new process
 * while the caller waits until that process has started its program.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static int wait_for( pid_t hChild )
{
	int nStatus = -1;

	if ( waitpid( hChild, &nStatus, 0 ) != hChild )
	{
		return ( -1 );
	}
	return ( WIFEXITED( nStatus ) ? WEXITSTATUS( nStatus ) : 1000 + WTERMSIG( nStatus ) );
}

int main( void )
{
	char *apzHello[] = { "hello", "from", "spawn", NULL };
	char *apzEcho[] = { "echo", "found", "by", "name", NULL };
	posix_spawn_file_actions_t sActions;
	char zLine[128];
	volatile int nShared = 1;
	int anPipe[2];
	pid_t hChild = -1;
	FILE *pFile;
	int nResult;
	int nLen;
	int nGot;

	setvbuf( stdout, NULL, _IONBF, 0 );

	/* a program by its path */
	nResult = posix_spawn( &hChild, "/bin/hello", NULL, NULL, apzHello, environ );
	/* in one piece after the wait: whether the child or this program
	   writes first after the start is not ours to say */
	nLen = wait_for( hChild );
	printf( "posix_spawn: %d child %d status %d\n", nResult, hChild > 0, nLen );

	/* a program that is not there: the parent hears of it */
	hChild = -1;
	nResult = posix_spawn( &hChild, "/bin/missing", NULL, NULL, apzHello, environ );
	printf( "missing program: %s\n", strerror( nResult ) );

	/* a program found on the PATH, its output sent to a pipe */
	pipe( anPipe );
	posix_spawn_file_actions_init( &sActions );
	posix_spawn_file_actions_adddup2( &sActions, anPipe[1], 1 );
	posix_spawn_file_actions_addclose( &sActions, anPipe[0] );
	nResult = posix_spawnp( &hChild, "echo", &sActions, NULL, apzEcho, environ );
	posix_spawn_file_actions_destroy( &sActions );
	close( anPipe[1] );
	/* to its end: echo writes its words one at a time, and a reader on
	   another processor may come between them */
	nLen = 0;
	while ( nLen < ( int )sizeof( zLine ) - 1 && ( nGot = read( anPipe[0], zLine + nLen, sizeof( zLine ) - 1 - nLen ) ) > 0 )
	{
		nLen += nGot;
	}
	zLine[nLen] = 0;
	close( anPipe[0] );
	printf( "posix_spawnp: %d status %d output: %s", nResult, wait_for( hChild ), zLine );

	/* the shell */
	nResult = system( "echo from the shell; exit 3" );
	printf( "system: status %d\n", WEXITSTATUS( nResult ) );
	printf( "system without a command: %d\n", system( NULL ) != 0 );

	pFile = popen( "echo read from popen", "r" );
	if ( pFile == NULL || fgets( zLine, sizeof( zLine ), pFile ) == NULL )
	{
		strcpy( zLine, "nothing\n" );
	}
	printf( "popen: %s", zLine );
	printf( "pclose: %d\n", pFile ? pclose( pFile ) : -1 );

	pFile = popen( "read word; echo popen was sent $word; exit 5", "w" );
	if ( pFile != NULL )
	{
		fputs( "this\n", pFile );
		nResult = pclose( pFile );
		printf( "pclose: status %d\n", WEXITSTATUS( nResult ) );
	}

	/* vfork(): the parent goes on only when the child has started its
	 * program or has ended. The child has a copy of the memory, which
	 * is not what Linux does: there the parent would see 2.
	 */
	hChild = vfork();
	if ( hChild == 0 )
	{
		execl( "/bin/hello", "hello", "from", "vfork", NULL );
		_exit( 99 );
	}
	printf( "vfork: status %d\n", wait_for( hChild ) );
	pipe( anPipe );
	hChild = vfork();
	if ( hChild == 0 )
	{
		nShared = 2;
		sleep( 1 );
		write( anPipe[1], "child", 5 );
		_exit( 4 );
	}
	/* had the parent not waited, the pipe would be empty */
	fcntl( anPipe[0], F_SETFL, O_NONBLOCK );
	nLen = read( anPipe[0], zLine, sizeof( zLine ) );
	printf( "vfork waits: %d status %d memory %d\n", nLen, wait_for( hChild ), nShared );

	/* pipe2() and dup3(), which the calls above use where they can */
	nResult = pipe2( anPipe, O_CLOEXEC | O_NONBLOCK );
	printf( "pipe2: %d flags %d %d", nResult, fcntl( anPipe[0], F_GETFD ), ( fcntl( anPipe[1], F_GETFL ) & O_NONBLOCK ) != 0 );
	printf( " empty %d\n", (int)read( anPipe[0], zLine, 1 ) );
	nResult = dup3( anPipe[0], 20, O_CLOEXEC );
	printf( "dup3: %d flags %d", nResult, fcntl( 20, F_GETFD ) );
	errno = 0;
	nResult = dup3( 20, 20, 0 );
	printf( " same file %d %s\n", nResult, strerror( errno ) );

	puts( "done" );
	return ( 0 );
}
