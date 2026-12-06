/*
 * The second program for the Linux-shaped system calls, run by files_test:
 * memory from the heap, reading and writing files, file information and a
 * directory listing.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int compare_names( const void *pA, const void *pB )
{
	return strcmp( *( char *const * )pA, *( char *const * )pB );
}

int main( int argc, char **argv )
{
	char zLine[64];
	char *apzNames[32];
	char *pSmall = malloc( 100 );
	char *pLarge = calloc( 1, 1024 * 1024 );
	struct stat sStat;
	struct dirent *psEntry;
	FILE *hFile;
	DIR *hDir;
	int nFile;
	int nCount = 0;
	int i;

	/* memory */
	if ( pSmall == NULL || pLarge == NULL )
	{
		printf( "malloc failed\n" );
		return 1;
	}
	i = pLarge[0] + pLarge[1024 * 1024 - 1];	/* new memory is zero */
	memset( pLarge, 0x5a, 1024 * 1024 );
	printf( "memory: %d %d\n", i, pLarge[1024 * 1024 - 1] );
	free( pLarge );
	free( pSmall );

	/* read a file from the test CD */
	hFile = fopen( "/test/test.sh", "r" );
	if ( hFile == NULL || fgets( zLine, sizeof( zLine ), hFile ) == NULL )
	{
		printf( "read failed: %s\n", strerror( errno ) );
		return 1;
	}
	fclose( hFile );
	printf( "read: %s", zLine );

	/* a missing file */
	nFile = open( "/test/missing", O_RDONLY );
	printf( "missing: %d %s\n", nFile, strerror( errno ) );

	/* write, look at and remove a file */
	nFile = open( "/tmp/files_test", O_WRONLY | O_CREAT | O_TRUNC, 0640 );
	if ( nFile < 0 || write( nFile, "0123456789", 10 ) != 10 || close( nFile ) != 0 )
	{
		printf( "write failed: %s\n", strerror( errno ) );
		return 1;
	}
	if ( stat( "/tmp/files_test", &sStat ) != 0 )
	{
		printf( "stat failed: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "stat: size %ld mode %o regular %d\n", ( long )sStat.st_size, ( unsigned )( sStat.st_mode & 0777 ), S_ISREG( sStat.st_mode ) );
	nFile = open( "/tmp/files_test", O_RDONLY );
	if ( nFile < 0 || lseek( nFile, 7, SEEK_SET ) != 7 || read( nFile, zLine, 16 ) != 3 )
	{
		printf( "seek or read failed: %s\n", strerror( errno ) );
		return 1;
	}
	zLine[3] = 0;
	printf( "seek: %s\n", zLine );
	close( nFile );
	if ( unlink( "/tmp/files_test" ) != 0 || stat( "/tmp/files_test", &sStat ) == 0 )
	{
		printf( "unlink failed\n" );
		return 1;
	}
	printf( "unlink: %s\n", strerror( errno ) );

	/* list a directory */
	hDir = opendir( "/test" );
	if ( hDir == NULL )
	{
		printf( "opendir failed: %s\n", strerror( errno ) );
		return 1;
	}
	while ( ( psEntry = readdir( hDir ) ) != NULL && nCount < 32 )
	{
		apzNames[nCount++] = strdup( psEntry->d_name );
	}
	closedir( hDir );
	qsort( apzNames, nCount, sizeof( char * ), compare_names );
	printf( "directory:" );
	for ( i = 0; i < nCount; ++i )
	{
		printf( " %s", apzNames[i] );
	}
	printf( "\n" );
	if ( stat( "/test", &sStat ) != 0 || !S_ISDIR( sStat.st_mode ) )
	{
		printf( "stat of a directory failed\n" );
		return 1;
	}
	printf( "done\n" );
	return 0;
}
