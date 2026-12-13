/*
 * Run by driver_load_test: a node of a driver that only the root has
 * (driver_load_slow.c), which is slow to start, is opened by two threads at
 * once. Opening /dev/test makes devfs know the directory; the driver's
 * first load fails. A second later, the first thread's open loads the
 * driver again, and the second thread's comes while it is being loaded:
 * it must wait for the driver and find its node. An open once the driver
 * is loaded finds it at once.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* opens and closes the node after the delay, in nanoseconds; returns errno */
static void *open_slow( void *pDelay )
{
	struct timespec sDelay = { 0, ( long )pDelay };
	int nFile;

	nanosleep( &sDelay, NULL );
	nFile = open( "/dev/test/slow", O_RDWR );
	if ( nFile < 0 )
	{
		return ( ( void * )( long )errno );
	}
	close( nFile );
	return ( NULL );
}

static const char *result( void *pError )
{
	return ( pError == NULL ? "ok" : strerror( ( int )( long )pError ) );
}

int main( void )
{
	struct timespec sScanned = { 1, 100000000 };
	pthread_t hFirst, hSecond;
	void *pFirst, *pSecond;
	int nDir;

	/* the directory stays known while the test runs */
	nDir = open( "/dev/test", O_RDONLY );
	printf( "/dev/test: %s\n", nDir >= 0 ? "ok" : strerror( errno ) );
	/* devfs scans a directory for drivers at most once a second */
	nanosleep( &sScanned, NULL );

	pthread_create( &hFirst, NULL, open_slow, ( void * )0L );
	pthread_create( &hSecond, NULL, open_slow, ( void * )300000000L );
	pthread_join( hFirst, &pFirst );
	pthread_join( hSecond, &pSecond );
	printf( "an open that loads the driver: %s\n", result( pFirst ) );
	printf( "an open while it loads: %s\n", result( pSecond ) );
	printf( "an open once it is loaded: %s\n", result( open_slow( ( void * )0L ) ) );
	close( nDir );
	return ( 0 );
}
