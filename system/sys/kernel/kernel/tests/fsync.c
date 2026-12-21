/*
 * The program of fsync_test, which runs from a disk: one process changes
 * files and has each change written with fsync(), while others look for
 * files, list a directory and read in the same volume. The file system then
 * writes its journal home and frees it, in which the others look.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define DIRECTORY	"/root/fsync"
#define READERS		3
#define FILES		40
#define CHANGES		150

static int put( const char *pzPath, const char *pzText )
{
	int nFile = open( pzPath, O_WRONLY | O_CREAT | O_TRUNC, 0600 );
	int nSize = strlen( pzText );
	int nError = ( nFile < 0 || write( nFile, pzText, nSize ) != nSize || fsync( nFile ) != 0 );

	if ( nFile >= 0 && close( nFile ) != 0 )
	{
		nError = 1;
	}
	return( nError );
}

/* Ends with the number of a check that failed, or by the signal of its
 * parent */
static void look( void )
{
	char zPath[64];
	char zText[64];
	struct stat sStat;
	struct dirent *psEntry;
	DIR *pDir;
	int nSeen;
	int nFile;
	int i;

	for ( ;; )
	{
		pDir = opendir( DIRECTORY );
		for ( nSeen = 0; pDir != NULL && ( psEntry = readdir( pDir ) ) != NULL; )
		{
			nSeen += ( strncmp( psEntry->d_name, "kept", 4 ) == 0 );
		}
		if ( pDir == NULL || nSeen != FILES )
		{
			_exit( 1 );
		}
		closedir( pDir );
		for ( i = 0; i < FILES; ++i )
		{
			snprintf( zPath, sizeof( zPath ), DIRECTORY "/kept%d", i );
			nFile = open( zPath, O_RDONLY );
			memset( zText, 0, sizeof( zText ) );
			if ( nFile < 0 || read( nFile, zText, sizeof( zText ) - 1 ) <= 0 || strcmp( zText, zPath ) != 0 )
			{
				_exit( 2 );
			}
			close( nFile );
			snprintf( zPath, sizeof( zPath ), DIRECTORY "/none%d", i );
			if ( stat( zPath, &sStat ) == 0 || errno != ENOENT )
			{
				_exit( 3 );
			}
		}
	}
}

int main( void )
{
	pid_t ahReaders[READERS];
	char zPath[64];
	char zNew[80];
	int nFailed = 0;
	int nStatus;
	int i;

	mkdir( DIRECTORY, 0700 );
	for ( i = 0; i < FILES; ++i )
	{
		snprintf( zPath, sizeof( zPath ), DIRECTORY "/kept%d", i );
		nFailed += put( zPath, zPath );
	}
	printf( "made: %d failed\n", nFailed );
	fflush( stdout );
	for ( i = 0; i < READERS; ++i )
	{
		ahReaders[i] = fork();
		if ( ahReaders[i] == 0 )
		{
			look();
		}
	}
	for ( i = 0; i < CHANGES; ++i )
	{
		snprintf( zPath, sizeof( zPath ), DIRECTORY "/changed%d", i % 7 );
		snprintf( zNew, sizeof( zNew ), "%s.new", zPath );
		nFailed += put( zNew, zNew );
		nFailed += ( rename( zNew, zPath ) != 0 );
		if ( i % 3 == 0 )
		{
			nFailed += ( unlink( zPath ) != 0 );
		}
	}
	printf( "changed: %d failed\n", nFailed );
	for ( i = 0; i < READERS; ++i )
	{
		kill( ahReaders[i], SIGKILL );
		waitpid( ahReaders[i], &nStatus, 0 );
		if ( WIFEXITED( nStatus ) )
		{
			printf( "a reader failed at check %d\n", WEXITSTATUS( nStatus ) );
		}
	}
	printf( "the end\n" );
	return( 0 );
}
