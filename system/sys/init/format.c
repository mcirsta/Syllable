/*
 * format: makes an empty file system on a device, /sbin/format.
 *
 * The driver of the file system does the work, in the kernel. Whatever the
 * device held is lost.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <syllable/filesystem.h>

int main( int argc, char **argv )
{
	if ( argc != 4 )
	{
		fprintf( stderr, "usage: %s DEVICE FILESYSTEM NAME\n", argv[0] );
		return( 2 );
	}
	if ( initialize_fs( argv[1], argv[2], argv[3], NULL, 0 ) < 0 )
	{
		fprintf( stderr, "%s: %s: %s\n", argv[0], argv[1], strerror( errno ) );
		return( 1 );
	}
	return( 0 );
}
