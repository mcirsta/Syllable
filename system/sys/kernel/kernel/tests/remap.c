/* Whole private mappings only. Force moves with an adjacent guard page. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <syllable/areas.h>
#include "access_fault.h"

#define PAGE 4096
#define RW ( PROT_READ | PROT_WRITE )
#define CHECK(x) do { if ( !(x) ) { printf( "remap failed line %d errno %d\n", __LINE__, errno ); exit( 1 ); } } while ( 0 )

static unsigned char *anonymous( size_t nSize )
{
	unsigned char *p = mmap( NULL, nSize, RW, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
	CHECK( p != MAP_FAILED );
	return p;
}

static unsigned char *guarded( size_t nSize )
{
	unsigned char *p = anonymous( nSize + PAGE );
	CHECK( mprotect( p + nSize, PAGE, PROT_NONE ) == 0 );
	return p;
}

static void inplace( void )
{
	/* Cross a page-directory boundary, discard dirty pages, then
	 * grow over the same addresses. New bytes must read as zero. */
	size_t nSize = 1027 * PAGE;
	unsigned char *p = anonymous( nSize );
	p[0] = 17;
	p[PAGE] = p[nSize-1] = 19;
	CHECK( mremap( p, nSize, 1, 0 ) == p && p[0] == 17 );
	CHECK( mprotect( p + PAGE, PAGE, RW ) == -1 && errno == ENOMEM );
	CHECK( mremap( p, 1, nSize-1, 0 ) == p );
	CHECK( p[0] == 17 && !p[PAGE] && !p[nSize-1] );
	CHECK( mremap( p, nSize, nSize, 0 ) == p );
	CHECK( mremap( p+1, nSize, PAGE, 0 ) == MAP_FAILED && errno == EINVAL );
	CHECK( mremap( p, 0, PAGE, 0 ) == MAP_FAILED && errno == EINVAL );
	CHECK( mremap( p, nSize, 0, 0 ) == MAP_FAILED && errno == EINVAL );
	CHECK( mremap( p, nSize, PAGE, MREMAP_FIXED | MREMAP_MAYMOVE, p+PAGE ) == MAP_FAILED && errno == EINVAL );
	CHECK( mremap( p, PAGE, PAGE*2, MREMAP_MAYMOVE ) == MAP_FAILED && errno == EFAULT );
	CHECK( mremap( p, nSize, 0x7ffff000, MREMAP_MAYMOVE ) == MAP_FAILED && errno == ENOMEM );
	CHECK( p[0] == 17 && munmap( p, nSize ) == 0 );
}

static void permissions( int nMode )
{
	unsigned char *p = guarded( 2 * PAGE );
	*p = 23;
	CHECK( mprotect( p, 2 * PAGE, nMode ) == 0 );
	CHECK( mremap( p, 2*PAGE, 3*PAGE, 0 ) == MAP_FAILED && errno == ENOMEM );
	unsigned char *q = mremap( p, 2*PAGE, 3*PAGE, MREMAP_MAYMOVE );
	CHECK( q != MAP_FAILED && q != p );
	CHECK( mprotect( p, PAGE, RW ) == -1 && errno == ENOMEM );
	CHECK( access_denied( p+2*PAGE, 0 ) );
	for ( int i = 0; i < 3; ++i )
	{
		CHECK( access_denied( q+i*PAGE, 1 ) );
		if ( nMode == PROT_NONE )
			CHECK( access_denied( q+i*PAGE, 0 ) );
	}
	CHECK( mprotect( q, 3 * PAGE, RW ) == 0 );
	CHECK( q[0] == 23 && !q[PAGE] && !q[2*PAGE] );
	q[2*PAGE] = 25;
	CHECK( munmap( q, 3 * PAGE ) == 0 && munmap( p+2*PAGE, PAGE ) == 0 );
}

static void excluded( void )
{
	int fd = open( "/boot/remap", O_RDONLY );
	CHECK( fd >= 0 );
	unsigned char *p = mmap( NULL, PAGE, PROT_READ, MAP_PRIVATE, fd, 0 );
	CHECK( p != MAP_FAILED && close( fd ) == 0 );
	CHECK( mremap( p, PAGE, 2*PAGE, MREMAP_MAYMOVE ) == MAP_FAILED && errno == EINVAL );
	CHECK( *p == 0x7f && munmap( p, PAGE ) == 0 );

	void *pBase = NULL, *pAlias = NULL;
	area_id hArea = create_area( "mmap", &pBase, PAGE, AREA_READ | AREA_WRITE, AREA_NO_LOCK );
	CHECK( hArea >= 0 );
	CHECK( mremap( pBase, PAGE, PAGE*2, MREMAP_MAYMOVE ) == MAP_FAILED && errno == EINVAL );
	area_id hAlias = clone_area( "alias", &pAlias, AREA_READ, AREA_NO_LOCK, hArea );
	CHECK( hAlias >= 0 );
	CHECK( mremap( pAlias, PAGE, PAGE*2, MREMAP_MAYMOVE ) == MAP_FAILED && errno == EINVAL );
	CHECK( access_denied( pAlias, 1 ) && delete_area( hAlias ) == 0 && delete_area( hArea ) == 0 );
}

/* Cross musl's mmap threshold in both directions. The allocator may
 * change the base address, but the live prefix must survive each resize. */
static void allocations( void )
{
	const size_t anSizes[] = { 8191, 150001, 524319, 131099, 1048591, 4095 };
	unsigned char *p = NULL;
	size_t nOld = 0;
	for ( int i = 0; i < sizeof( anSizes ) / sizeof( anSizes[0] ); ++i )
	{
		size_t nNew = anSizes[i];
		p = realloc( p, nNew );
		CHECK( p != NULL );
		for ( size_t j = 0; j < nNew && j < nOld; ++j )
			CHECK( p[j] == ( unsigned char )( j + i - 1 ) );
		for ( size_t j = 0; j < nNew; ++j )
			p[j] = j + i;
		nOld = nNew;
	}
	free( p );
}

static void inherited( void )
{
	unsigned char *p = guarded( PAGE );
	*p = 41;
	pid_t hChild = fork();
	CHECK( hChild >= 0 );
	if ( hChild == 0 )
	{
		unsigned char *q = mremap( p, PAGE, 2*PAGE, MREMAP_MAYMOVE );
		CHECK( q != MAP_FAILED && q != p && q[0] == 41 && !q[PAGE] );
		q[0] = 42;
		_exit( q[0] != 42 );
	}
	int nStatus;
	CHECK( waitpid( hChild, &nStatus, 0 ) == hChild && nStatus == 0 );
	CHECK( *p == 41 && munmap( p, 2*PAGE ) == 0 );
}

static pthread_barrier_t g_sBarrier;
static volatile unsigned char *g_pSource;

static void *reader( void *p )
{
	for ( int i = 0; i < 32; ++i )
	{
		pthread_barrier_wait( &g_sBarrier );
		CHECK( *g_pSource == 73 );
		pthread_barrier_wait( &g_sBarrier );
		pthread_barrier_wait( &g_sBarrier );
		CHECK( *g_pSource == 37 );
		pthread_barrier_wait( &g_sBarrier );
	}
	return NULL;
}

static void reuse( void )
{
	pthread_t hReader;
	CHECK( pthread_barrier_init( &g_sBarrier, NULL, 2 ) == 0 );
	CHECK( pthread_create( &hReader, NULL, reader, NULL ) == 0 );
	for ( int i = 0; i < 32; ++i )
	{
		unsigned char *p = guarded( PAGE );
		g_pSource = p;
		*p = 73;
		pthread_barrier_wait( &g_sBarrier );
		pthread_barrier_wait( &g_sBarrier );
		unsigned char *q = mremap( p, PAGE, 3*PAGE, MREMAP_MAYMOVE );
		CHECK( q != MAP_FAILED && q != p && *q == 73 );
		CHECK( mmap( p, PAGE, RW, MAP_FIXED | MAP_ANONYMOUS | MAP_PRIVATE, -1, 0 ) == p );
		*p = 37;
		pthread_barrier_wait( &g_sBarrier );
		pthread_barrier_wait( &g_sBarrier );
		CHECK( *q == 73 && munmap( q, 3*PAGE ) == 0 && munmap( p, 2*PAGE ) == 0 );
	}
	CHECK( pthread_join( hReader, NULL ) == 0 );
	pthread_barrier_destroy( &g_sBarrier );
}

/* The hint must leave an ordinary, movable, private mapping. */
static void populated( void )
{
	size_t n = 512 * PAGE;
	unsigned char *p = mmap( NULL, n, RW, MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0 );
	CHECK( p != MAP_FAILED );
	for ( size_t i = 0; i < n; i += PAGE )
	{
		CHECK( !p[i] && !p[i+PAGE-1] );
		p[i] = 27;
	}
	pid_t child = fork();
	CHECK( child >= 0 );
	if ( !child )
	{
		p[0] = 39;
		_exit( p[0] != 39 || p[n-PAGE] != 27 );
	}
	int status;
	CHECK( waitpid( child, &status, 0 ) == child && status == 0 && p[0] == 27 );
	p = mremap( p, n, n+PAGE, MREMAP_MAYMOVE );
	CHECK( p != MAP_FAILED && p[0] == 27 && p[n-PAGE] == 27 && !p[n] );
	CHECK( munmap( p, n+PAGE ) == 0 );
	p = mmap( NULL, PAGE, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0 );
	CHECK( p != MAP_FAILED && !*p && access_denied( p, 1 ) );
	CHECK( munmap( p, PAGE ) == 0 );
}

int main( void )
{
	setvbuf( stdout, NULL, _IOLBF, 0 );
	populated();
	inplace();
	permissions( PROT_READ );
	permissions( PROT_NONE );
	excluded();
	allocations();
	inherited();
	reuse();
	puts( "remap passed" );
	return 0;
}
