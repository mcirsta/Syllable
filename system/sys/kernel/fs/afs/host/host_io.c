/* The program's half of the afs tools for the build host (see host.h): what
 * the driver's half needs from the C library, and copying a tree of files
 * to and from the volume.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/xattr.h>
#include <unistd.h>

#include "host.h"
#include "host_io.h"

int g_bVerbose = 0;

/* Where the volume starts in the image: for what the driver reads and
 * writes. */
long long g_nVolumeBase = 0;

int host_open( const char *pzPath, int bWrite )
{
	return( open( pzPath, ( bWrite ? O_RDWR : O_RDONLY ) | O_LARGEFILE ) );
}

void host_close( int nFile )
{
	close( nFile );
}

long long host_size( int nFile )
{
	struct stat sStat;

	return( ( fstat( nFile, &sStat ) < 0 ) ? -1 : sStat.st_size - g_nVolumeBase );
}

int host_pread( int nFile, void *pBuffer, unsigned nSize, long long nPos )
{
	return( ( pread( nFile, pBuffer, nSize, nPos + g_nVolumeBase ) == ( ssize_t )nSize ) ? 0 : -1 );
}

int host_pwrite( int nFile, const void *pBuffer, unsigned nSize, long long nPos )
{
	return( ( pwrite( nFile, pBuffer, nSize, nPos + g_nVolumeBase ) == ( ssize_t )nSize ) ? 0 : -1 );
}

void *host_alloc( unsigned nSize )
{
	return( calloc( 1, nSize ) );
}

void host_free( void *pBlock )
{
	free( pBlock );
}

long long host_time( void )
{
	struct timeval sTime;

	gettimeofday( &sTime, NULL );
	return( sTime.tv_sec * 1000000LL + sTime.tv_usec );
}

/* The driver logs what it does as well as what goes wrong. */
void host_message( const char *pzText )
{
	if( g_bVerbose || strstr( pzText, "rror" ) != NULL || strstr( pzText, "PANIC" ) != NULL || strstr( pzText, "Panic" ) != NULL || strstr( pzText, "WARNING" ) != NULL )
	{
		fputs( pzText, stderr );
	}
}

void host_report( const char *pzText )
{
	fputs( pzText, stdout );
}

void host_exit( int nCode )
{
	exit( nCode );
}

static int failed( const char *pzWhat, const char *pzPath, int nError )
{
	fprintf( stderr, "%s %s: %s\n", pzWhat, pzPath, ( nError < 0 ) ? afsh_error( nError ) : strerror( errno ) );
	return( -1 );
}

static char g_zAttrNames[65536];
static char g_anAttrValue[65536];

/* The attributes of a file or directory go with it: on the host they are
 * the extended attributes user.NAME, in the volume the attributes NAME.
 * The host has no types for them, so one that goes in has none and the
 * type of one that comes out is lost. Not those of links, which have no
 * such attributes on the host.
 */
static int copy_attrs_in( const char *pzFrom, const char *pzTo )
{
	ssize_t nSize = llistxattr( pzFrom, g_zAttrNames, sizeof( g_zAttrNames ) );
	char *pzName;

	if( nSize < 0 )
	{
		/* a file system without them has none */
		return( ( errno == ENOTSUP || errno == ENOSYS ) ? 0 : failed( "Cannot read the attributes of", pzFrom, 0 ) );
	}
	for( pzName = g_zAttrNames; pzName < g_zAttrNames + nSize; pzName += strlen( pzName ) + 1 )
	{
		ssize_t nLen;
		int nError;

		if( strncmp( pzName, "user.", 5 ) != 0 || pzName[5] == '\0' )
		{
			continue;
		}
		nLen = lgetxattr( pzFrom, pzName, g_anAttrValue, sizeof( g_anAttrValue ) );
		if( nLen < 0 )
		{
			return( failed( "Cannot read an attribute of", pzFrom, 0 ) );
		}
		nError = afsh_set_attr( pzTo, pzName + 5, g_anAttrValue, nLen );
		if( nError < 0 )
		{
			return( failed( "Cannot write an attribute of", pzTo, nError ) );
		}
	}
	return( 0 );
}

static int copy_attrs_out( const char *pzFrom, const char *pzTo )
{
	static int bSaid = 0;
	char zName[300];
	int nSize = afsh_list_attrs( pzFrom, g_zAttrNames, sizeof( g_zAttrNames ) );
	char *pzName;

	if( nSize < 0 )
	{
		return( failed( "Cannot read the attributes of", pzFrom, nSize ) );
	}
	for( pzName = g_zAttrNames; pzName < g_zAttrNames + nSize; pzName += strlen( pzName ) + 1 )
	{
		int nLen = afsh_get_attr( pzFrom, pzName, g_anAttrValue, sizeof( g_anAttrValue ) );

		if( nLen < 0 )
		{
			return( failed( "Cannot read an attribute of", pzFrom, nLen ) );
		}
		snprintf( zName, sizeof( zName ), "user.%.255s", pzName );
		if( lsetxattr( pzTo, zName, g_anAttrValue, nLen, 0 ) < 0 )
		{
			if( errno != ENOTSUP && errno != ENOSYS && errno != EPERM )
			{
				return( failed( "Cannot write an attribute of", pzTo, 0 ) );
			}
			if( bSaid == 0 )
			{
				fprintf( stderr, "%s: the attributes of the files are left out, the file system does not take them\n", pzTo );
				bSaid = 1;
			}
			break;
		}
	}
	return( 0 );
}

/* Copies a file, a link or a directory with all that is in it to the
 * volume. pzTo must not be there, unless both are directories.
 */
int copy_in( const char *pzFrom, const char *pzTo )
{
	char zFrom[PATH_MAX];
	char zTo[PATH_MAX];
	struct stat sStat;
	int nError;

	if( lstat( pzFrom, &sStat ) < 0 )
	{
		return( failed( "Cannot read", pzFrom, 0 ) );
	}
	if( S_ISLNK( sStat.st_mode ) )
	{
		ssize_t nLen = readlink( pzFrom, zFrom, sizeof( zFrom ) - 1 );

		if( nLen < 0 )
		{
			return( failed( "Cannot read", pzFrom, 0 ) );
		}
		zFrom[nLen] = '\0';
		nError = afsh_symlink( pzTo, zFrom );
		return( ( nError < 0 ) ? failed( "Cannot make", pzTo, nError ) : 0 );
	}
	if( S_ISDIR( sStat.st_mode ) )
	{
		struct afsh_stat sThere;
		struct dirent *psEntry;
		DIR *pDir;

		if( afsh_stat( pzTo, &sThere ) < 0 )
		{
			nError = afsh_mkdir( pzTo, sStat.st_mode & 07777 );
			if( nError < 0 )
			{
				return( failed( "Cannot make", pzTo, nError ) );
			}
		}
		pDir = opendir( pzFrom );
		if( pDir == NULL )
		{
			return( failed( "Cannot read", pzFrom, 0 ) );
		}
		while( ( psEntry = readdir( pDir ) ) != NULL )
		{
			if( strcmp( psEntry->d_name, "." ) == 0 || strcmp( psEntry->d_name, ".." ) == 0 )
			{
				continue;
			}
			snprintf( zFrom, sizeof( zFrom ), "%s/%s", pzFrom, psEntry->d_name );
			snprintf( zTo, sizeof( zTo ), "%s/%s", pzTo, psEntry->d_name );
			if( copy_in( zFrom, zTo ) < 0 )
			{
				closedir( pDir );
				return( -1 );
			}
		}
		closedir( pDir );
	}
	else if( S_ISREG( sStat.st_mode ) )
	{
		static char anBuffer[65536];
		int nFile = open( pzFrom, O_RDONLY | O_LARGEFILE );
		ssize_t nLen;

		if( nFile < 0 )
		{
			return( failed( "Cannot read", pzFrom, 0 ) );
		}
		nError = afsh_create( pzTo, sStat.st_mode & 07777 );
		if( nError < 0 )
		{
			close( nFile );
			return( failed( "Cannot make", pzTo, nError ) );
		}
		while( ( nLen = read( nFile, anBuffer, sizeof( anBuffer ) ) ) > 0 )
		{
			nError = afsh_write( anBuffer, nLen );
			if( nError < 0 )
			{
				break;
			}
		}
		close( nFile );
		afsh_close();
		if( nLen < 0 )
		{
			return( failed( "Cannot read", pzFrom, 0 ) );
		}
		if( nError < 0 )
		{
			return( failed( "Cannot write", pzTo, nError ) );
		}
	}
	else
	{
		fprintf( stderr, "%s is not a file, a link or a directory: left out\n", pzFrom );
		return( 0 );
	}
	if( copy_attrs_in( pzFrom, pzTo ) < 0 )
	{
		return( -1 );
	}
	/* after what is in a directory, which changes its time */
	nError = afsh_set( pzTo, sStat.st_mode & 07777, sStat.st_mtime );
	return( ( nError < 0 ) ? failed( "Cannot set the mode and time of", pzTo, nError ) : 0 );
}

/* The names in a directory of the volume, each ended by a 0 and the last by
 * two. Only one directory of the volume is open at a time, so they are all
 * read before any of them is used.
 */
static char *read_names( const char *pzPath )
{
	char zName[NAME_MAX + 1];
	size_t nSize = 1;
	char *pzNames = calloc( 1, 1 );
	int nError = afsh_opendir( pzPath );

	if( nError < 0 || pzNames == NULL )
	{
		failed( "Cannot read", pzPath, nError );
		return( NULL );
	}
	while( ( nError = afsh_readdir( zName, sizeof( zName ) ) ) == 1 )
	{
		size_t nLen = strlen( zName ) + 1;

		pzNames = realloc( pzNames, nSize + nLen );
		if( pzNames == NULL )
		{
			nError = -12;
			break;
		}
		memcpy( pzNames + nSize - 1, zName, nLen );
		nSize += nLen;
		pzNames[nSize - 1] = '\0';
	}
	afsh_closedir();
	if( nError < 0 )
	{
		failed( "Cannot read", pzPath, nError );
		return( NULL );
	}
	return( pzNames );
}

/* Copies a file, a link or a directory with all that is in it from the
 * volume. Owners are not kept.
 */
int copy_out( const char *pzFrom, const char *pzTo )
{
	char zFrom[PATH_MAX];
	char zTo[PATH_MAX];
	struct afsh_stat sStat;
	struct timeval asTimes[2];
	int nError = afsh_stat( pzFrom, &sStat );

	if( nError < 0 )
	{
		return( failed( "Cannot read", pzFrom, nError ) );
	}
	if( S_ISLNK( sStat.nMode ) )
	{
		nError = afsh_readlink( pzFrom, zFrom, sizeof( zFrom ) );
		if( nError < 0 )
		{
			return( failed( "Cannot read", pzFrom, nError ) );
		}
		return( ( symlink( zFrom, pzTo ) < 0 ) ? failed( "Cannot make", pzTo, 0 ) : 0 );
	}
	if( S_ISDIR( sStat.nMode ) )
	{
		char *pzNames = read_names( pzFrom );
		char *pzName;

		if( pzNames == NULL )
		{
			return( -1 );
		}
		if( mkdir( pzTo, 0700 ) < 0 && errno != EEXIST )
		{
			free( pzNames );
			return( failed( "Cannot make", pzTo, 0 ) );
		}
		for( pzName = pzNames; *pzName != '\0'; pzName += strlen( pzName ) + 1 )
		{
			snprintf( zFrom, sizeof( zFrom ), "%s/%s", pzFrom, pzName );
			snprintf( zTo, sizeof( zTo ), "%s/%s", pzTo, pzName );
			if( copy_out( zFrom, zTo ) < 0 )
			{
				free( pzNames );
				return( -1 );
			}
		}
		free( pzNames );
	}
	else if( S_ISREG( sStat.nMode ) )
	{
		static char anBuffer[65536];
		int nFile = open( pzTo, O_WRONLY | O_CREAT | O_EXCL | O_LARGEFILE, 0600 );

		if( nFile < 0 )
		{
			return( failed( "Cannot make", pzTo, 0 ) );
		}
		nError = afsh_open( pzFrom );
		if( nError < 0 )
		{
			close( nFile );
			return( failed( "Cannot read", pzFrom, nError ) );
		}
		while( ( nError = afsh_read( anBuffer, sizeof( anBuffer ) ) ) > 0 )
		{
			if( write( nFile, anBuffer, nError ) != nError )
			{
				afsh_close();
				close( nFile );
				return( failed( "Cannot write", pzTo, 0 ) );
			}
		}
		afsh_close();
		close( nFile );
		if( nError < 0 )
		{
			return( failed( "Cannot read", pzFrom, nError ) );
		}
	}
	else
	{
		fprintf( stderr, "%s is not a file, a link or a directory: left out\n", pzFrom );
		return( 0 );
	}
	if( copy_attrs_out( pzFrom, pzTo ) < 0 )
	{
		return( -1 );
	}
	if( chmod( pzTo, sStat.nMode & 07777 ) < 0 )
	{
		return( failed( "Cannot set the mode of", pzTo, 0 ) );
	}
	asTimes[0].tv_sec = asTimes[1].tv_sec = sStat.nMTime;
	asTimes[0].tv_usec = asTimes[1].tv_usec = 0;
	utimes( pzTo, asTimes );
	return( 0 );
}

/* Prints what is in a directory of the volume, or the one line of a file. */
int list( const char *pzPath )
{
	char zPath[PATH_MAX];
	struct afsh_stat sStat;
	char *pzNames;
	char *pzName;
	int nError = afsh_stat( pzPath, &sStat );

	if( nError < 0 )
	{
		return( failed( "Cannot read", pzPath, nError ) );
	}
	if( S_ISDIR( sStat.nMode ) == 0 )
	{
		printf( "%06o %5d %5d %10lld %s\n", sStat.nMode, sStat.nUid, sStat.nGid, sStat.nSize, pzPath );
		return( 0 );
	}
	pzNames = read_names( pzPath );
	if( pzNames == NULL )
	{
		return( -1 );
	}
	for( pzName = pzNames; *pzName != '\0'; pzName += strlen( pzName ) + 1 )
	{
		snprintf( zPath, sizeof( zPath ), "%s/%s", pzPath, pzName );
		nError = afsh_stat( zPath, &sStat );
		if( nError < 0 )
		{
			free( pzNames );
			return( failed( "Cannot read", zPath, nError ) );
		}
		printf( "%06o %5d %5d %10lld %s", sStat.nMode, sStat.nUid, sStat.nGid, sStat.nSize, pzName );
		if( S_ISLNK( sStat.nMode ) && afsh_readlink( zPath, zPath, sizeof( zPath ) ) >= 0 )
		{
			printf( " -> %s", zPath );
		}
		printf( "\n" );
	}
	free( pzNames );
	return( 0 );
}
