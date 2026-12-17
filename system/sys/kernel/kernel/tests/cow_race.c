/* A page of a file that one mapping has changed must not be given to another
 * one. Both are private (MAP_PRIVATE). The kernel gives a page that is in
 * memory for one mapping to the next that reads it, unless the processor has
 * marked it as written; that mark was lost when it came at the wrong moment,
 * and a program got a library as another program had relocated it.
 *
 * Two threads map the same file, again and again. The writer reads a page,
 * tells the reader, and writes the page a little later, each time after
 * another delay; the reader meanwhile reads the page for the first time, and
 * must get what the file has. Needs two processors to find anything.
 *
 *   cow_race [seconds]
 */
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define PAGES		64
#define PAGE		4096
#define FILE_VALUE	1000		/* page n of the file begins with this + n */
#define MAX_DELAY	3000		/* turns of an empty loop */

static int g_nFile;
static atomic_int g_nRound;		/* the mapping that the writer works on */
static atomic_int g_nRead;		/* pages that the writer has read */
static atomic_int g_nDone;		/* pages that the reader has read */
static atomic_int g_bStop;

static char *map( void )
{
	char *pMem = mmap( NULL, PAGES * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE, g_nFile, 0 );

	if ( pMem == MAP_FAILED )
	{
		perror( "mmap" );
		exit( 1 );
	}
	return pMem;
}

/* Waits until *pnValue is nValue at least */
static void wait_for( atomic_int *pnValue, int nValue )
{
	int i;

	for ( i = 1; atomic_load( pnValue ) < nValue; ++i )
	{
		/* the other thread may need this processor */
		if ( i % 100000 == 0 )
		{
			sched_yield();
		}
	}
}

static void *writer( void *pData )
{
	unsigned int nRandom = 1;
	int nRound, i, nPage = 0;

	for ( nRound = 1;; ++nRound )
	{
		char *pMem;

		wait_for( &g_nRound, nRound );
		if ( atomic_load( &g_bStop ) )
		{
			return NULL;
		}
		pMem = map();
		for ( i = 0; i < PAGES; ++i )
		{
			volatile int *pnPage = ( volatile int * )( pMem + i * PAGE );
			int nValue = *pnPage;
			volatile int nDelay;

			nRandom = nRandom * 1103515245 + 12345;
			nDelay = ( nRandom >> 8 ) % MAX_DELAY;
			atomic_store( &g_nRead, ++nPage );
			while ( nDelay > 0 )
			{
				nDelay--;
			}
			*pnPage = nValue + 100000;
			wait_for( &g_nDone, nPage );
		}
		munmap( pMem, PAGES * PAGE );
	}
}

int main( int argc, char **argv )
{
	time_t nEnd = time( NULL ) + ( argc > 1 ? atoi( argv[1] ) : 10 );
	int i, nRound, nPage = 0, nWrong = 0;
	char zName[] = "/tmp/cow_raceXXXXXX";
	pthread_t hWriter;

	g_nFile = mkstemp( zName );
	if ( g_nFile < 0 )
	{
		perror( "mkstemp" );
		return 1;
	}
	unlink( zName );
	for ( i = 0; i < PAGES; ++i )
	{
		int anPage[PAGE / sizeof( int )] = { FILE_VALUE + i };

		if ( write( g_nFile, anPage, PAGE ) != PAGE )
		{
			perror( "write" );
			return 1;
		}
	}
	if ( pthread_create( &hWriter, NULL, writer, NULL ) != 0 )
	{
		printf( "pthread_create failed\n" );
		return 1;
	}
	for ( nRound = 1; time( NULL ) < nEnd; ++nRound )
	{
		char *pMem = map();

		atomic_store( &g_nRound, nRound );
		for ( i = 0; i < PAGES; ++i )
		{
			int nValue;

			wait_for( &g_nRead, nPage + 1 );
			nValue = *( volatile int * )( pMem + i * PAGE );
			if ( nValue != FILE_VALUE + i && nWrong++ < 5 )
			{
				printf( "page %d is %d, not %d\n", i, nValue, FILE_VALUE + i );
			}
			atomic_store( &g_nDone, ++nPage );
		}
		munmap( pMem, PAGES * PAGE );
	}
	atomic_store( &g_bStop, 1 );
	atomic_store( &g_nRound, nRound );
	pthread_join( hWriter, NULL );
	printf( "%d pages read\nnot as in the file: %d\n", nPage, nWrong );
	return nPage == 0 || nWrong != 0;
}
