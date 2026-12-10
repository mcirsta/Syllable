/* mkfs.afs for the build host: makes an afs volume in an image file, with
 * the afs driver's own code (see host.h).
 *
 *   mkfs.afs [-v] [-L NAME] [-s SIZE] [-d DIRECTORY] IMAGE
 *
 * -s makes the image, of SIZE bytes (K, M and G are understood); without it
 * the image must be there. -d copies what is in DIRECTORY to the volume,
 * all of it owned by root. -v shows what the driver logs.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "host.h"
#include "host_io.h"

static int usage( void )
{
	fprintf( stderr, "Usage: mkfs.afs [-v] [-L NAME] [-s SIZE] [-d DIRECTORY] IMAGE\n" );
	return( 1 );
}

int main( int argc, char **argv )
{
	const char *pzName = "Syllable";
	const char *pzDir = NULL;
	long long nSize = 0;
	int nError;
	int nOpt;

	while( ( nOpt = getopt( argc, argv, "vL:s:d:" ) ) != -1 )
	{
		char *pzEnd;

		switch( nOpt )
		{
			case 'v':
				g_bVerbose = 1;
				break;
			case 'L':
				pzName = optarg;
				break;
			case 'd':
				pzDir = optarg;
				break;
			case 's':
				nSize = strtoll( optarg, &pzEnd, 10 );
				if( *pzEnd == 'K' || *pzEnd == 'k' )
				{
					nSize <<= 10;
				}
				else if( *pzEnd == 'M' || *pzEnd == 'm' )
				{
					nSize <<= 20;
				}
				else if( *pzEnd == 'G' || *pzEnd == 'g' )
				{
					nSize <<= 30;
				}
				if( nSize <= 0 )
				{
					return( usage() );
				}
				break;
			default:
				return( usage() );
		}
	}
	if( optind != argc - 1 )
	{
		return( usage() );
	}
	if( nSize > 0 )
	{
		int nFile = open( argv[optind], O_WRONLY | O_CREAT | O_TRUNC | O_LARGEFILE, 0644 );

		if( nFile < 0 || ftruncate( nFile, nSize ) < 0 )
		{
			perror( argv[optind] );
			return( 1 );
		}
		close( nFile );
	}
	nError = afsh_format( argv[optind], pzName );
	if( nError < 0 )
	{
		fprintf( stderr, "Cannot format %s: %s\n", argv[optind], afsh_error( nError ) );
		return( 1 );
	}
	if( pzDir != NULL )
	{
		int nResult;

		nError = afsh_mount( argv[optind], 0 );
		if( nError < 0 )
		{
			fprintf( stderr, "Cannot mount %s: %s\n", argv[optind], afsh_error( nError ) );
			return( 1 );
		}
		afsh_owner( 0, 0 );
		nResult = copy_in( pzDir, "/" );
		nError = afsh_unmount();
		if( nError < 0 )
		{
			fprintf( stderr, "Cannot unmount %s: %s\n", argv[optind], afsh_error( nError ) );
			return( 1 );
		}
		if( nResult < 0 )
		{
			return( 1 );
		}
	}
	return( 0 );
}
