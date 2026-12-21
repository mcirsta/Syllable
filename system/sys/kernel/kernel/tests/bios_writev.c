/*
 * Run by bios_writev_test, with a floppy that the BIOS disk driver has: a
 * writev() of more than the driver writes at a time (64 KB) is written
 * whole and read back (drivers/disk/bios/bdd.c bdd_writev(); the cache
 * writes its blocks with writev()). The floppy is kept from run to run: what
 * an earlier run wrote is cleared first, with write().
 */
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/uio.h>
#include <unistd.h>

#define SIZE ( 160 * 1024 )

static unsigned char g_anOut[SIZE];
static unsigned char g_anIn[SIZE];

int main( void )
{
	struct iovec asVec[3];
	ssize_t nDone;
	int nFile;
	int i;

	for( i = 0; i < SIZE; i++ )
	{
		g_anOut[i] = ( i * 7 + i / 512 ) & 0xff;
	}
	nFile = open( "/dev/disk/bios/fda/raw", O_RDWR );
	if( nFile < 0 )
	{
		perror( "open /dev/disk/bios/fda/raw" );
		return 1;
	}
	/* pieces of sizes the driver's own does not divide */
	asVec[0].iov_base = g_anOut;
	asVec[0].iov_len = 40000;
	asVec[1].iov_base = g_anOut + 40000;
	asVec[1].iov_len = 70000;
	asVec[2].iov_base = g_anOut + 110000;
	asVec[2].iov_len = SIZE - 110000;
	memset( g_anIn, 0, SIZE );
	lseek( nFile, 512, SEEK_SET );
	nDone = write( nFile, g_anIn, SIZE );
	printf( "write of zeros: %zd of %d\n", nDone, SIZE );
	lseek( nFile, 512, SEEK_SET );
	nDone = writev( nFile, asVec, 3 );
	printf( "writev: %zd of %d\n", nDone, SIZE );
	lseek( nFile, 512, SEEK_SET );
	nDone = read( nFile, g_anIn, SIZE );
	printf( "read: %zd of %d\n", nDone, SIZE );
	for( i = 0; i < SIZE && g_anIn[i] == g_anOut[i]; i++ )
	{
	}
	if( i < SIZE )
	{
		printf( "read back: differs from byte %d\n", i );
	}
	else
	{
		printf( "read back: as written\n" );
	}
	close( nFile );
	return 0;
}
