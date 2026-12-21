/*
 * Run by fsync_error_test, with /run/f a FAT disk of which QEMU fails every
 * write (blkdebug). As in Linux, a write of the cache that fails is not done
 * again, and fsync() and fdatasync() answer EIO for it: also for one the
 * cache did in the background, and once for each file that was open at the
 * time, not for one opened later unless nobody was told of it yet
 * (kernel/bcache.c, kernel/vfs/vfs.c sys_fsync()).
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void report( const char *pzWhat, int nResult )
{
	printf( "%s: %s\n", pzWhat, nResult == 0 ? "ok" : strerror( errno ) );
}

static int put( int nFile, const char *pzText )
{
	return ( write( nFile, pzText, strlen( pzText ) ) == strlen( pzText ) ? 0 : -1 );
}

int main( void )
{
	int a = open( "/run/f/a", O_WRONLY | O_CREAT | O_TRUNC, 0644 );
	int b = open( "/run/f/b", O_WRONLY | O_CREAT | O_TRUNC, 0644 );
	int c, d;

	if ( a < 0 || b < 0 )
	{
		perror( "open" );
		return ( 1 );
	}
	report( "write a", put( a, "one\n" ) );
	report( "fsync a", fsync( a ) );
	report( "fsync a again", fsync( a ) );
	/* b was open when the write failed */
	report( "fsync b", fsync( b ) );
	report( "fsync b again", fsync( b ) );
	/* c was not */
	c = open( "/run/f/a", O_RDONLY );
	report( "fsync c, opened after", fsync( c ) );
	/* the cache writes b's data in the background, within two seconds */
	report( "write b", put( b, "two\n" ) );
	sleep( 4 );
	/* d is opened after that failure, which nobody was told of yet */
	d = open( "/run/f/a", O_RDONLY );
	report( "fsync d, opened after an error not told", fsync( d ) );
	report( "fsync d again", fsync( d ) );
	report( "fdatasync b, written in the background", fdatasync( b ) );
	report( "fdatasync b again", fdatasync( b ) );
	close( a );
	close( b );
	close( c );
	close( d );
	return ( 0 );
}
