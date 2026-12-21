/*
 * Run by file_locks_test: fcntl() locks that wait (F_SETLKW,
 * kernel/vfs/flock.c). A waiter gets the lock when its holder ends, and
 * the part that the holder unlocks while it lives on; a signal ends the
 * wait with EINTR. Before them an F_UNLCK of a file that has no locks,
 * whose lock of the kernel's stack must not stay in the list of all locks
 * that a waiting F_SETLKW looks through. A lock wants the file open for
 * what it locks (kernel/vfs/vfs.c lock_file()).
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define FILE_NAME "/run/file_locks"

static int set_lock( int nFile, int nCmd, int nType, off_t nStart, off_t nLen )
{
	struct flock sLock;

	memset( &sLock, 0, sizeof( sLock ) );
	sLock.l_type = nType;
	sLock.l_whence = SEEK_SET;
	sLock.l_start = nStart;
	sLock.l_len = nLen;
	return fcntl( nFile, nCmd, &sLock );
}

static void report( const char *pzWhat, int nResult )
{
	printf( "%s: %s\n", pzWhat, nResult == 0 ? "ok" : strerror( errno ) );
}

/* A child that takes a write lock of nStart, nLen, tells the parent, and
 * then sleeps nHold seconds, unlocks nUnlockStart, nUnlockLen if nUnlockLen
 * is not 0, sleeps nAfter seconds and ends. */
static pid_t holder( off_t nStart, off_t nLen, int nHold, off_t nUnlockStart, off_t nUnlockLen, int nAfter )
{
	int anPipe[2];
	char nByte;
	pid_t hChild;

	pipe( anPipe );
	hChild = fork();
	if ( hChild == 0 )
	{
		int nFile = open( FILE_NAME, O_RDWR );

		if ( set_lock( nFile, F_SETLK, F_WRLCK, nStart, nLen ) < 0 )
		{
			perror( "holder: F_SETLK" );
			_exit( 1 );
		}
		write( anPipe[1], "x", 1 );
		sleep( nHold );
		if ( nUnlockLen != 0 )
		{
			set_lock( nFile, F_SETLK, F_UNLCK, nUnlockStart, nUnlockLen );
			sleep( nAfter );
		}
		_exit( 0 );
	}
	read( anPipe[0], &nByte, 1 );
	close( anPipe[0] );
	close( anPipe[1] );
	return hChild;
}

static void on_alarm( int nSignal )
{
}

int main( void )
{
	struct sigaction sAction;
	pid_t hChild;
	int nFile;
	int nResult;

	nFile = open( FILE_NAME, O_RDWR | O_CREAT | O_TRUNC, 0644 );
	write( nFile, "0123456789", 10 );
	report( "unlock with no locks", set_lock( nFile, F_SETLK, F_UNLCK, 0, 0 ) );
	nResult = open( FILE_NAME, O_RDONLY );
	report( "write lock, open for reading", set_lock( nResult, F_SETLK, F_WRLCK, 0, 0 ) );
	report( "read lock, open for reading", set_lock( nResult, F_SETLK, F_RDLCK, 0, 0 ) );
	set_lock( nResult, F_SETLK, F_UNLCK, 0, 0 );
	close( nResult );
	nResult = open( FILE_NAME, O_WRONLY );
	report( "read lock, open for writing", set_lock( nResult, F_SETLK, F_RDLCK, 0, 0 ) );
	report( "lock of type 7", set_lock( nResult, F_SETLK, 7, 0, 0 ) );
	close( nResult );

	hChild = holder( 0, 0, 1, 0, 0, 0 );
	report( "F_SETLK while another holds it", set_lock( nFile, F_SETLK, F_WRLCK, 0, 0 ) == 0 ? -2 : 0 );
	nResult = set_lock( nFile, F_SETLKW, F_WRLCK, 0, 0 );
	report( "F_SETLKW, the holder ends", nResult );
	waitpid( hChild, NULL, 0 );
	set_lock( nFile, F_SETLK, F_UNLCK, 0, 0 );

	hChild = holder( 0, 100, 1, 50, 50, 3 );
	nResult = set_lock( nFile, F_SETLKW, F_WRLCK, 50, 50 );
	report( "F_SETLKW of a part that the holder unlocks", nResult );
	printf( "the holder still lives: %s\n", waitpid( hChild, NULL, WNOHANG ) == 0 ? "yes" : "no" );
	waitpid( hChild, NULL, 0 );
	set_lock( nFile, F_SETLK, F_UNLCK, 0, 0 );

	memset( &sAction, 0, sizeof( sAction ) );
	sAction.sa_handler = on_alarm;
	sigaction( SIGALRM, &sAction, NULL );
	hChild = holder( 0, 0, 3, 0, 0, 0 );
	alarm( 1 );
	report( "F_SETLKW ended by a signal", set_lock( nFile, F_SETLKW, F_WRLCK, 0, 0 ) );
	waitpid( hChild, NULL, 0 );
	close( nFile );
	unlink( FILE_NAME );
	return 0;
}
