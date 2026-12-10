/* afscp for the build host: copies files to and from an afs volume in an
 * image file, with the afs driver's own code (see host.h).
 *
 *   afscp [-v] [-o BYTES] IMAGE ls [PATH]
 *   afscp [-v] [-o BYTES] IMAGE put FROM PATH
 *   afscp [-v] [-o BYTES] IMAGE get PATH TO
 *
 * PATH is on the volume. put and get copy a file, a link or a directory
 * with all that is in it; what they make must not be there yet, unless it
 * is a directory. What put makes is owned by root. -v shows what the driver
 * logs. -o is for a volume in a partition: where it starts in the image.
 * ls and get mount the volume read-only and do not write to the image.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "host_io.h"

static int usage( void )
{
	fprintf( stderr, "Usage: afscp [-v] [-o BYTES] IMAGE ls [PATH]\n       afscp [-v] [-o BYTES] IMAGE put FROM PATH\n       afscp [-v] [-o BYTES] IMAGE get PATH TO\n" );
	return( 1 );
}

int main( int argc, char **argv )
{
	const char *pzImage;
	const char *pzVerb;
	int bWrite;
	int nResult;
	int nError;

	if( argc > 1 && strcmp( argv[1], "-v" ) == 0 )
	{
		g_bVerbose = 1;
		argv++;
		argc--;
	}
	if( argc > 2 && strcmp( argv[1], "-o" ) == 0 )
	{
		g_nVolumeBase = strtoll( argv[2], NULL, 0 );
		argv += 2;
		argc -= 2;
	}
	if( argc < 3 )
	{
		return( usage() );
	}
	pzImage = argv[1];
	pzVerb = argv[2];
	bWrite = strcmp( pzVerb, "put" ) == 0;
	if( ( strcmp( pzVerb, "ls" ) == 0 && argc <= 4 ) == 0 && ( ( bWrite || strcmp( pzVerb, "get" ) == 0 ) && argc == 5 ) == 0 )
	{
		return( usage() );
	}
	nError = afsh_mount( pzImage, bWrite == 0 );
	if( nError < 0 )
	{
		fprintf( stderr, "Cannot mount %s: %s\n", pzImage, afsh_error( nError ) );
		return( 1 );
	}
	if( bWrite )
	{
		afsh_owner( 0, 0 );
		nResult = copy_in( argv[3], argv[4] );
	}
	else if( strcmp( pzVerb, "get" ) == 0 )
	{
		nResult = copy_out( argv[3], argv[4] );
	}
	else
	{
		nResult = list( ( argc == 4 ) ? argv[3] : "/" );
	}
	nError = afsh_unmount();
	if( nError < 0 )
	{
		fprintf( stderr, "Cannot unmount %s: %s\n", pzImage, afsh_error( nError ) );
		return( 1 );
	}
	return( ( nResult < 0 ) ? 1 : 0 );
}
