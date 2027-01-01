/* Run on a disposable disk. Only SYLLABLE_SWAP_TEST adds call 4135. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <syllable/areas.h>
#include <syllable/sysinfo.h>
#include "access_fault.h"

#define PAGE 4096
#define CHECK(expr) do { if ( !( expr ) ) { printf( "swap test failed at %d, errno %d\n", __LINE__, errno ); exit( 1 ); } } while ( 0 )

/* Even a new unlinked regular file must reject the kernel-only reserve
 * operation from userspace. Ordinary gaps must still read back as zero. */
static void reserve_access( void )
{
	int nFile = open( "/boot/swap-probe", O_RDWR | O_CREAT | O_EXCL, 0600 );
	int nSize = PAGE;
	char nByte = 1;

	CHECK( nFile >= 0 && unlink( "/boot/swap-probe" ) == 0 );
	CHECK( ioctl( nFile, 0x53575001, &nSize ) < 0 && errno == ENOTTY );
	CHECK( pwrite( nFile, "x", 1, PAGE ) == 1 );
	CHECK( pread( nFile, &nByte, 1, PAGE - 1 ) == 1 && nByte == 0 );
	CHECK( close( nFile ) == 0 );
}

static void pressure( void )
{
	/* Keep a populated plane alive across ordinary disk pressure. */
	volatile unsigned char *plane = mmap( NULL, 128 * PAGE, PROT_READ | PROT_WRITE,
	                                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0 );
	CHECK( plane != MAP_FAILED );
	for ( int i = 0; i < 128; ++i )
		plane[i*PAGE] = i+1;
	system_info sInfo;
	CHECK( get_system_info( &sInfo ) == 0 );
	/* Leave enough demand to force disk I/O even after cache reclaim. */
	int nPages = sInfo.nFreePages + sInfo.nBlockCacheSize / PAGE + 128;
	printf( "touching %d pages with %d free\n", nPages, sInfo.nFreePages );
	CHECK( nPages > 512 );
	volatile uint32_t *p = mmap( NULL, ( nPages + 1 ) * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
	CHECK( p != MAP_FAILED );
	void *pGuard = ( char * )p + nPages * PAGE;
	CHECK( mprotect( pGuard, PAGE, PROT_NONE ) == 0 );
	/* Check the entire page, including each of its four disk blocks. */
	int nWords = nPages * ( PAGE / sizeof( *p ) );
	for ( int i = 0; i < nWords; ++i )
		p[i] = 0x9e3779b9U * i;
	/* Move the live working set while parts of it are on disk. */
	void *pMoved = mremap( ( void * )p, nPages * PAGE, ( nPages + 1 ) * PAGE, MREMAP_MAYMOVE );
	CHECK( pMoved != MAP_FAILED && pMoved != p && munmap( pGuard, PAGE ) == 0 );
	p = pMoved;
	CHECK( p[nWords] == 0 );
	for ( int i = nWords - 1; i >= 0; --i )
		CHECK( p[i] == 0x9e3779b9U * i );
	CHECK( munmap( ( void * )p, ( nPages + 1 ) * PAGE ) == 0 );
	for ( int i = 0; i < 128; ++i )
		CHECK( plane[i*PAGE] == i+1 && !plane[i*PAGE+1] );
	CHECK( munmap( ( void * )plane, 128 * PAGE ) == 0 );
}

enum { USED, EVICT, FAIL_WRITE, FAIL_READ, FAIL_BATCH, BATCH };
#define TEST(addr, op) syscall( 4135, addr, op )

static pthread_barrier_t g_sStart;
static volatile unsigned char *g_pPage;

static void *reader( void *p )
{
	pthread_barrier_wait( &g_sStart );
	CHECK( *g_pPage == 73 );
	return NULL;
}

/* Only this thread changes the word. Losing even a single store across
 * the other CPU's invalidation and writeback changes the final count. */
static void *writer( void *p )
{
	volatile uint32_t *pCount = p;
	for ( int i = 0; i < 32; ++i )
	{
		pthread_barrier_wait( &g_sStart );
		for ( int j = 0; j < 65536; ++j )
			++*pCount;
		pthread_barrier_wait( &g_sStart );
	}
	return NULL;
}

/* No automatic pressure in this 512 MiB test. Fill the actual file,
 * verify a failed batch, the short last run, exhaustion and slot reuse. */
static void full_file( void )
{
	const int nPages = 64 * 1024 * 1024 / PAGE;
	volatile uint32_t *p = mmap( NULL, nPages * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
	CHECK( p != MAP_FAILED );
	for ( int i = 0; i < nPages; ++i )
		p[i * ( PAGE / 4 )] = 1 + i;
	CHECK( TEST( p, FAIL_BATCH ) == -1 && errno == EIO && TEST( NULL, USED ) == 0 );
	for ( int i = 0; i < 8; ++i )
		CHECK( p[i * ( PAGE / 4 )] == 1 + i );
	int nOut = 0;
	while ( nOut < nPages - 1 )
	{
		int n = TEST( p + nOut * ( PAGE / 4 ), BATCH );
		CHECK( n > 0 && ( nOut != 0 || n > 1 ) );
		nOut += n;
	}
	CHECK( TEST( NULL, USED ) == nPages - 1 );
	volatile uint32_t *pLast = p + ( nPages - 1 ) * ( PAGE / 4 );
	CHECK( TEST( pLast, EVICT ) == -1 && errno == ENOSPC && *pLast == nPages );
	for ( int i = 0; i < nPages - 1; i += 127 )
		CHECK( p[i * ( PAGE / 4 )] == 1 + i );
	CHECK( TEST( pLast, EVICT ) == 0 && *pLast == nPages );
	CHECK( munmap( ( void * )p, nPages * PAGE ) == 0 && TEST( NULL, USED ) == 0 );
	puts( "swap exhaustion passed" );
}

/* Moving must transfer the slots without reading them in. Shrinking
 * must release just the discarded slot. */
static void remap_swapped( void )
{
	unsigned char *p = mmap( NULL, 3 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
	CHECK( p != MAP_FAILED && mprotect( p + 2*PAGE, PAGE, PROT_NONE ) == 0 );
	p[0] = 18;
	p[PAGE] = 36;
	CHECK( TEST( p, EVICT ) == 0 && TEST( p + PAGE, EVICT ) == 0 );
	CHECK( mprotect( p, 2*PAGE, PROT_READ ) == 0 && TEST( NULL, USED ) == 2 );
	CHECK( mremap( p, 2*PAGE, 3*PAGE, 0 ) == MAP_FAILED && errno == ENOMEM );
	unsigned char *q = mremap( p, 2*PAGE, 3*PAGE, MREMAP_MAYMOVE );
	CHECK( q != MAP_FAILED && q != p && TEST( NULL, USED ) == 2 );
	CHECK( mremap( q, 3*PAGE, PAGE, 0 ) == q && TEST( NULL, USED ) == 1 );
	CHECK( *q == 18 && access_denied( q, 1 ) && TEST( NULL, USED ) == 0 );
	CHECK( munmap( q, PAGE ) == 0 && munmap( p + 2*PAGE, PAGE ) == 0 );
}

static void faults( void )
{
	int nStatus;
	unsigned char *p = mmap( NULL, 3 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
	CHECK( p != MAP_FAILED );
	p += PAGE;
	g_pPage = p;
	*g_pPage = 73;
	CHECK( TEST( NULL, USED ) == 0 );
	CHECK( TEST( p, FAIL_WRITE ) == -1 && errno == EIO );
	CHECK( TEST( NULL, USED ) == 0 && *g_pPage == 73 );
	CHECK( TEST( p, EVICT ) == 0 );
	CHECK( TEST( p, FAIL_READ ) == -1 && errno == EIO && TEST( NULL, USED ) == 1 );
	/* Change the permissions while absent, splitting twice. */
	CHECK( mprotect( p, PAGE, PROT_READ ) == 0 && access_denied( p, 1 ) );
	CHECK( *g_pPage == 73 && TEST( NULL, USED ) == 0 && access_denied( p, 1 ) );
	CHECK( TEST( p, EVICT ) == 0 && mprotect( p, PAGE, PROT_NONE ) == 0 );
	CHECK( access_denied( p, 0 ) && access_denied( p, 1 ) && TEST( NULL, USED ) == 1 );
	CHECK( mprotect( p, PAGE, PROT_READ | PROT_WRITE ) == 0 );
	pid_t hChild = fork();
	CHECK( hChild >= 0 );
	if ( hChild == 0 )
	{
		CHECK( *g_pPage == 73 );
		*g_pPage = 12;
		_exit( *g_pPage != 12 );
	}
	CHECK( waitpid( hChild, &nStatus, 0 ) == hChild && nStatus == 0 && TEST( NULL, USED ) == 1 );
	pthread_t ahReaders[4];
	CHECK( pthread_barrier_init( &g_sStart, NULL, 4 ) == 0 );
	for ( int i = 0; i < 4; ++i )
		CHECK( pthread_create( &ahReaders[i], NULL, reader, NULL ) == 0 );
	for ( int i = 0; i < 4; ++i )
		CHECK( pthread_join( ahReaders[i], NULL ) == 0 );
	pthread_barrier_destroy( &g_sStart );
	CHECK( TEST( NULL, USED ) == 0 );
	pthread_t hWriter;
	volatile uint32_t *pCount = ( volatile uint32_t * )p;
	*pCount = 0;
	CHECK( pthread_barrier_init( &g_sStart, NULL, 2 ) == 0 );
	CHECK( pthread_create( &hWriter, NULL, writer, p ) == 0 );
	for ( int i = 0; i < 32; ++i )
	{
		pthread_barrier_wait( &g_sStart );
		CHECK( TEST( p, EVICT ) == 0 );
		pthread_barrier_wait( &g_sStart );
		CHECK( *pCount == ( i + 1 ) * 65536U );
	}
	CHECK( pthread_join( hWriter, NULL ) == 0 );
	pthread_barrier_destroy( &g_sStart );
	CHECK( TEST( p, EVICT ) == 0 );
	CHECK( munmap( p - PAGE, 3 * PAGE ) == 0 && TEST( NULL, USED ) == 0 );

	char *pBase = NULL, *pAlias = NULL;
	area_id hArea = create_area( "private", ( void ** )&pBase, PAGE, AREA_READ | AREA_WRITE, AREA_NO_LOCK );
	CHECK( hArea >= 0 );
	*pBase = 11;
	CHECK( TEST( pBase, EVICT ) == 0 );
	area_id hAlias = clone_area( "alias", ( void ** )&pAlias, AREA_READ, AREA_NO_LOCK, hArea );
	CHECK( hAlias >= 0 && *pAlias == 11 && TEST( NULL, USED ) == 0 );
	*pBase = 22;
	CHECK( *pAlias == 22 && access_denied( pAlias, 1 ) );
	CHECK( TEST( pBase, EVICT ) == -1 && errno == EBUSY );
	CHECK( delete_area( hAlias ) == 0 && delete_area( hArea ) == 0 );
	hArea = create_area( "locked", ( void ** )&pBase, PAGE, AREA_READ | AREA_WRITE, AREA_FULL_LOCK );
	CHECK( hArea >= 0 && TEST( pBase, EVICT ) == -1 && errno == EBUSY );
	CHECK( delete_area( hArea ) == 0 );
	int nFile = open( "/boot/swap", O_RDONLY );
	CHECK( nFile >= 0 );
	p = mmap( NULL, PAGE, PROT_READ, MAP_PRIVATE, nFile, 0 );
	CHECK( p != MAP_FAILED && *p == 0x7f && TEST( p, EVICT ) == -1 && errno == EBUSY );
	CHECK( munmap( p, PAGE ) == 0 && close( nFile ) == 0 );
	remap_swapped();
	full_file();
}

int main( int argc, char **argv )
{
	setvbuf( stdout, NULL, _IOLBF, 0 );
	reserve_access();
	if ( argc == 2 && !strcmp( argv[1], "faults" ) )
		faults();
	else
		pressure();
	puts( "swap test passed" );
	return 0;
}
