/* fsck.afs for the build host: checks an afs volume in an image file (see
 * check.c for what is checked and how).
 *
 *   fsck.afs [-r] [-o BYTES] IMAGE
 *
 * Without -r the image is only read. With -r the journal is written back
 * and the bitmap and the count of used blocks are put right, if nothing
 * else is wrong with the volume; no other fault is repaired. -r also gives
 * a sound volume what it can be without: each file its name in its inode,
 * and the indexes the values that files had before the index was made.
 * That is done with the driver's own code.
 * -o is for a volume in a partition: where it starts in the image.
 *
 * The result is 0 for a sound volume, 1 if it was repaired, 4 if faults
 * are left and 8 if the volume could not be checked.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "host_io.h"

int main( int argc, char **argv )
{
	int bRepair = 0;
	long long nBase = 0;
	int bUnnamed;
	int bIndexes;
	int nResult;

	for( ;; )
	{
		if( argc > 1 && strcmp( argv[1], "-r" ) == 0 )
		{
			bRepair = 1;
			argv++;
			argc--;
		}
		else if( argc > 2 && strcmp( argv[1], "-o" ) == 0 )
		{
			nBase = strtoll( argv[2], NULL, 0 );
			argv += 2;
			argc -= 2;
		}
		else
		{
			break;
		}
	}
	if( argc != 2 )
	{
		fprintf( stderr, "Usage: fsck.afs [-r] [-o BYTES] IMAGE\n" );
		return( 8 );
	}
	nResult = afsh_check( argv[1], nBase, bRepair, &bUnnamed, &bIndexes );
	if( bRepair && nResult <= 1 && ( bUnnamed || bIndexes ) )
	{
		long long nNames;
		long long nValues;
		int nError;

		g_nVolumeBase = nBase;
		nError = afsh_mount( argv[1], 0 );
		if( nError >= 0 )
		{
			nError = afsh_fill( bIndexes, &nNames, &nValues );
			if( nError < 0 )
			{
				afsh_unmount();
			}
			else
			{
				nError = afsh_unmount();
			}
		}
		if( nError < 0 )
		{
			printf( "Names and indexes could not be filled in: %s\n", afsh_error( nError ) );
			return( 8 );
		}
		if( nNames != 0 )
		{
			printf( "%lld files were given their name in the inode\n", nNames );
			nResult = 1;
		}
		if( nValues != 0 )
		{
			printf( "%lld values were added to the indexes\n", nValues );
			nResult = 1;
		}
	}
	if( nResult == 1 && bRepair == 0 )
	{
		printf( "fsck.afs -r repairs this\n" );
		return( 4 );
	}
	return( nResult );
}
