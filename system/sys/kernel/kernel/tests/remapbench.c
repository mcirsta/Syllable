/* Manual only. Compare the same resident pages with and without mremap. */
#define _GNU_SOURCE
#include <cpuid.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

#define PAGE 4096
#define MIB (1024 * 1024)
#define CHECK(x) do { if ( !(x) ) { printf( "remapbench failed line %d errno %d\n", __LINE__, errno ); exit( 1 ); } } while ( 0 )

static int64_t micros( void )
{
	struct timespec sNow;
	clock_gettime( CLOCK_MONOTONIC, &sNow );
	return ( int64_t )sNow.tv_sec * 1000000 + sNow.tv_nsec / 1000;
}

/* The guest tick can be longer than a successful resize. Report elapsed
 * TSC ticks too, calibrated against the full run including setup. */
static int g_bTSC;

static uint64_t ticks( void )
{
	return g_bTSC ? __builtin_ia32_rdtsc() : 0;
}

static unsigned char *map( size_t nSize )
{
	unsigned char *p = mmap( NULL, nSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
	CHECK( p != MAP_FAILED );
	return p;
}

/* Return the time in the resize only. Keep page faults to populate the
 * source and the integrity checks outside the timing. */
static void measure( const char *pzName, int bGuard, int bShrink, int bLibc )
{
	const size_t nOld = 16 * MIB;
	const size_t nNew = bShrink ? 8 * MIB : 24 * MIB;
	const size_t nKeep = bShrink ? nNew : nOld;
	int64_t nTotal = 0;
	uint64_t nTicks = 0;
	int nCopies = 0, nSame = 0;

	for ( int i = 0; i < 5; ++i )
	{
		unsigned char *p, *pGuard = NULL;
		if ( bLibc )
			p = malloc( nOld );
		else if ( bGuard )
		{
			p = map( nOld + PAGE );
			pGuard = p + nOld;
			CHECK( mprotect( pGuard, PAGE, PROT_NONE ) == 0 );
		}
		else
		{
			p = map( 24 * MIB );
			CHECK( munmap( p + nOld, 8 * MIB ) == 0 );
		}
		CHECK( p != NULL );
		for ( size_t j = 0; j < nOld; j += PAGE )
			p[j] = ( j / PAGE + i ) % 251 + 1;
		uintptr_t nAddress = ( uintptr_t )p;
		int64_t nStart = micros();
		uint64_t nBegin = ticks();
		unsigned char *q;
		if ( bLibc )
		{
			q = realloc( p, nNew );
			CHECK( q != NULL );
		}
		else
		{
			q = mremap( p, nOld, nNew, MREMAP_MAYMOVE );
			if ( q == MAP_FAILED )
			{
				CHECK( errno == ENOSYS );
				++nCopies;
				q = map( nNew );
				memcpy( q, p, nKeep );
				CHECK( munmap( p, nOld ) == 0 );
			}
		}
		nTicks += ticks() - nBegin;
		nTotal += micros() - nStart;
		nSame += ( uintptr_t )q == nAddress;
		for ( size_t j = 0; j < nKeep; j += PAGE )
			CHECK( q[j] == ( j / PAGE + i ) % 251 + 1 );
		if ( bLibc )
			free( q );
		else
			CHECK( munmap( q, nNew ) == 0 );
		if ( pGuard )
			CHECK( munmap( pGuard, PAGE ) == 0 );
	}
	printf( "remapbench %s total_us=%lld runs=5 same=%d explicit_copies=%d ticks=%llu\n",
	        pzName, ( long long )nTotal, nSame, nCopies, ( unsigned long long )nTicks );
}

int main( void )
{
	setvbuf( stdout, NULL, _IOLBF, 0 );
	unsigned int a, b, c, d;
	g_bTSC = __get_cpuid( 1, &a, &b, &c, &d ) && ( d & ( 1U << 4 ) );
	int64_t nStart = micros();
	uint64_t nBegin = ticks();
	for ( int i = 0; i < 3; ++i )
	{
		measure( "grow", 0, 0, 0 );
		measure( "move", 1, 0, 0 );
		measure( "shrink", 0, 1, 0 );
		measure( "realloc", 0, 0, 1 );
	}
	uint64_t nTicks = ticks() - nBegin;
	printf( "remapbench clock_us=%lld ticks=%llu\n", ( long long )( micros() - nStart ), ( unsigned long long )nTicks );
	puts( "remapbench passed" );
	return 0;
}
