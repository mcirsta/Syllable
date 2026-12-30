/* Manual QEMU benchmark. Use a disposable disk with swap enabled. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <syllable/sysinfo.h>
#include <time.h>

#define SAMPLE 3072
#define WORDS ( 4096 / sizeof( uint32_t ) )
static uint32_t g_anWrite[SAMPLE], g_anRead[SAMPLE];

static int64_t micros( void )
{
	struct timespec sNow;
	clock_gettime( CLOCK_MONOTONIC, &sNow );
	return ( int64_t )sNow.tv_sec * 1000000 + sNow.tv_nsec / 1000;
}

static int compare( const void *a, const void *b )
{
	uint32_t x = *( const uint32_t * )a, y = *( const uint32_t * )b;
	return ( x > y ) - ( x < y );
}

static void report( const char *pzName, int64_t nElapsed, uint32_t *panSamples )
{
	qsort( panSamples, SAMPLE, sizeof( *panSamples ), compare );
	printf( "%s %lld ms, p50 %u p95 %u p99 %u us\n", pzName, ( long long )( nElapsed / 1000 ),
	        panSamples[SAMPLE / 2], panSamples[95 * SAMPLE / 100], panSamples[99 * SAMPLE / 100] );
}

int main( void )
{
	system_info sInfo;
	setvbuf( stdout, NULL, _IOLBF, 0 );
	if ( get_system_info( &sInfo ) < 0 || sInfo.nMaxPages < 2 * SAMPLE )
		return 1;
	/* Fix the footprint by installed RAM so reclaiming cache cannot make
	 * the measured workload larger. Sample the ends under most pressure. */
	int nPages = sInfo.nMaxPages - SAMPLE;
	printf( "start %lld ms, free %d cache %d pages %d\n", ( long long )( micros() / 1000 ),
	        sInfo.nFreePages, sInfo.nBlockCacheSize, nPages );
	volatile uint32_t *p = mmap( NULL, nPages * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
	if ( p == MAP_FAILED )
		return 1;
	for ( int i = 0; i < SAMPLE; ++i )
		g_anRead[i] = g_anWrite[i] = 0;
	int64_t nStart = micros();
	for ( int i = 0; i < nPages; ++i )
	{
		int j = i - ( nPages - SAMPLE );
		int64_t nTime = j >= 0 ? micros() : 0;
		p[i * WORDS] = i + 1;
		p[( i + 1 ) * WORDS - 1] = ~i;
		if ( j >= 0 )
			g_anWrite[j] = micros() - nTime;
	}
	int64_t nMid = micros();
	for ( int i = nPages - 1; i >= 0; --i )
	{
		int64_t nTime = i < SAMPLE ? micros() : 0;
		if ( p[i * WORDS] != i + 1 || p[( i + 1 ) * WORDS - 1] != ( uint32_t )~i )
			return 1;
		if ( i < SAMPLE )
			g_anRead[i] = micros() - nTime;
	}
	int64_t nEnd = micros();
	if ( munmap( ( void * )p, nPages * 4096 ) < 0 || get_system_info( &sInfo ) < 0 )
		return 1;
	report( "write", nMid - nStart, g_anWrite );
	report( "read", nEnd - nMid, g_anRead );
	printf( "recovered %d free, cache %d\n", sInfo.nFreePages, sInfo.nBlockCacheSize );
	puts( "swap benchmark passed" );
	return 0;
}
