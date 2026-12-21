/*
 * Changing the files of /etc, for the admin service (files.h)
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "files.h"

int rewrite_file( const char *pzPath, mode_t nMode, line_function *pWrite, void *pArgument )
{
	char zNew[64];
	char *pzLine = NULL;
	size_t nSize = 0;
	FILE *psOld;
	FILE *psNew = NULL;
	int nError = 0;
	int nFile;

	psOld = fopen( pzPath, "re" );
	if ( psOld == NULL && errno != ENOENT )
	{
		return( errno );
	}
	snprintf( zNew, sizeof( zNew ), "%s.new", pzPath );
	unlink( zNew );
	nFile = open( zNew, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600 );
	if ( nFile < 0 || fchmod( nFile, nMode ) < 0 || ( psNew = fdopen( nFile, "w" ) ) == NULL )
	{
		nError = errno;
		if ( nFile >= 0 )
		{
			close( nFile );
			unlink( zNew );
		}
		if ( psOld != NULL )
		{
			fclose( psOld );
		}
		return( nError );
	}
	while ( psOld != NULL && getline( &pzLine, &nSize, psOld ) > 0 )
	{
		pzLine[strcspn( pzLine, "\n" )] = '\0';
		pWrite( psNew, pzLine, pArgument );
	}
	if ( psOld != NULL )
	{
		if ( ferror( psOld ) )
		{
			nError = EIO;
		}
		fclose( psOld );
	}
	pWrite( psNew, NULL, pArgument );
	if ( fflush( psNew ) != 0 || fsync( nFile ) < 0 )
	{
		nError = errno;
	}
	else if ( ferror( psNew ) )
	{
		nError = EIO;
	}
	fclose( psNew );
	free( pzLine );
	if ( nError == 0 && rename( zNew, pzPath ) < 0 )
	{
		nError = errno;
	}
	if ( nError != 0 )
	{
		unlink( zNew );
	}
	return( nError );
}

int replace_link( const char *pzTarget, const char *pzPath )
{
	char zNew[64];
	int nError = 0;

	snprintf( zNew, sizeof( zNew ), "%s.new", pzPath );
	unlink( zNew );
	if ( symlink( pzTarget, zNew ) < 0 || rename( zNew, pzPath ) < 0 )
	{
		nError = errno;
		unlink( zNew );
	}
	return( nError );
}
