/*
 * For install_test: puts the running system on a disk with libinstall and
 * prints its progress, one line a step.
 *
 *   install DISK BOOT ROOT LIMINE
 */
#include <stdio.h>
#include <string.h>

#include "install.h"

static void progress( const char *pzStep, int nPercent, void *pData )
{
	( void )pData;
	printf( "%3d%% %s\n", nPercent, pzStep );
	fflush( stdout );
}

int main( int argc, char **argv )
{
	struct install_source sSource;
	char zError[256];

	if ( argc != 5 )
	{
		fprintf( stderr, "usage: %s DISK BOOT ROOT LIMINE\n", argv[0] );
		return( 2 );
	}
	sSource.boot = argv[2];
	sSource.root = argv[3];
	sSource.limine = argv[4];
	if ( install_system( argv[1], &sSource, progress, NULL, zError, sizeof( zError ) ) < 0 )
	{
		printf( "install failed: %s\n", zError );
		return( 1 );
	}
	printf( "installed\n" );
	return( 0 );
}
