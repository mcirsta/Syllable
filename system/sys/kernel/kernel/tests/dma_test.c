/*
 * For dma_test: a driver that tries <kernel/dma_map.h> when it is started and
 * writes what it found to the kernel's log. The last line is
 * "dma_test: passed" or "dma_test: N checks failed".
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/string.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/areas.h>
#include <kernel/malloc.h>
#include <kernel/dma_map.h>
#include <macros.h>

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "dma_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

/* The physical memory of the kernel is also mapped where it is, so what is
   at a physical address can be read there. */
static uint8 at_physical( uint64 nAddress )
{
	return ( *( uint8 * )( uintptr_t )nAddress );
}

static void test_memory( void )
{
	DMALimits_s sLow = { .dl_nMaxAddress = 0xfff };
	uint64 nAddress = 0, nPage;
	uint8 *pMemory;
	int i;

	pMemory = alloc_dma_memory( NULL, 3 * PAGE_SIZE - 100, 64, &nAddress );
	CHECK( pMemory != NULL );
	if ( pMemory == NULL )
	{
		return;
	}
	CHECK( ( nAddress & ( PAGE_SIZE - 1 ) ) == 0 );
	for ( i = 0; i < 3; i++ )
	{
		pMemory[i * PAGE_SIZE + 5] = 0x40 + i;
		CHECK( get_kernel_physical_address( pMemory + i * PAGE_SIZE + 5, &nPage ) == 0 );
		CHECK( nPage == nAddress + i * PAGE_SIZE + 5 );
		CHECK( at_physical( nAddress + i * PAGE_SIZE + 5 ) == 0x40 + i );
		CHECK( pMemory[i * PAGE_SIZE + 6] == 0 );
	}
	free_dma_memory( pMemory, 3 * PAGE_SIZE - 100 );

	CHECK( alloc_dma_memory( &sLow, PAGE_SIZE, 64, &nAddress ) == NULL );
	CHECK( alloc_dma_memory( NULL, PAGE_SIZE, 2 * PAGE_SIZE, &nAddress ) == NULL );
	CHECK( alloc_dma_memory( NULL, PAGE_SIZE, 48, &nAddress ) == NULL );
}

/* kmalloc() memory is in one physical piece, at its own address. */
static void test_kmalloc( DMAMap_s *psMap )
{
	uint8 *pBuffer = kmalloc( 12000, MEMF_KERNEL );

	CHECK( pBuffer != NULL );
	if ( pBuffer == NULL )
	{
		return;
	}
	CHECK( load_dma_map( psMap, pBuffer + 3, 10000 ) == 0 );
	CHECK( psMap->dm_nSegs == 1 );
	CHECK( psMap->dm_asSegs[0].ds_nAddress == ( uintptr_t )pBuffer + 3 );
	CHECK( psMap->dm_asSegs[0].ds_nSize == 10000 );
	sync_dma_map( psMap, DMA_BEFORE_WRITE );
	sync_dma_map( psMap, DMA_AFTER_WRITE );
	unload_dma_map( psMap );
	CHECK( psMap->dm_nSegs == 0 );
	kfree( pBuffer );
}

/* An area is made of pages from anywhere, and its address is not a
   physical one: the case a driver gets wrong without a map. */
static void test_area( DMAMap_s *psMap )
{
	const size_t nSize = 8 * PAGE_SIZE;
	uint8 *pBuffer = NULL;
	area_id hArea;
	size_t nOffset = 0;
	uint64 nAddress;
	int i;

	hArea = create_area( "dma_test", ( void ** )&pBuffer, nSize, nSize, AREA_ANY_ADDRESS | AREA_FULL_ACCESS | AREA_KERNEL, AREA_FULL_LOCK );
	CHECK( hArea >= 0 );
	if ( hArea < 0 )
	{
		return;
	}
	for ( i = 0; i < nSize; i++ )
	{
		pBuffer[i] = i * 7 + i / PAGE_SIZE;
	}
	CHECK( load_dma_map( psMap, pBuffer + 100, nSize - 300 ) == 0 );
	CHECK( psMap->dm_nSegs >= 1 );
	CHECK( psMap->dm_asSegs[0].ds_nAddress != ( uintptr_t )pBuffer + 100 );
	for ( i = 0; i < psMap->dm_nSegs; i++ )
	{
		DMASegment_s *psSeg = &psMap->dm_asSegs[i];
		size_t n;

		CHECK( get_kernel_physical_address( pBuffer + 100 + nOffset, &nAddress ) == 0 );
		CHECK( psSeg->ds_nAddress == nAddress );
		for ( n = 0; n < psSeg->ds_nSize; n += 509 )
		{
			if ( at_physical( psSeg->ds_nAddress + n ) != pBuffer[100 + nOffset + n] )
			{
				CHECK( !"the piece holds the buffer's bytes" );
				break;
			}
		}
		nOffset += psSeg->ds_nSize;
	}
	CHECK( nOffset == nSize - 300 );
	printk( "dma_test: an area of %d pages is %d pieces\n", ( int )( nSize / PAGE_SIZE ), psMap->dm_nSegs );
	unload_dma_map( psMap );
	delete_area( hArea );
}

static void test_limits( void )
{
	DMALimits_s sLimits = { .dl_nMaxSegs = 16 };
	DMAMap_s *psMap;
	uint64 nAddress = 0;
	uint8 *pMemory = alloc_dma_memory( NULL, 4 * PAGE_SIZE, PAGE_SIZE, &nAddress );
	int i;

	CHECK( pMemory != NULL );
	if ( pMemory == NULL )
	{
		return;
	}

	/* a piece ends where a page does */
	sLimits.dl_nBoundary = PAGE_SIZE;
	psMap = create_dma_map( &sLimits );
	CHECK( psMap != NULL );
	CHECK( load_dma_map( psMap, pMemory + 16, 4 * PAGE_SIZE - 16 ) == 0 );
	CHECK( psMap->dm_nSegs == 4 );
	CHECK( psMap->dm_asSegs[0].ds_nSize == PAGE_SIZE - 16 );
	for ( i = 1; i < 4; i++ )
	{
		CHECK( psMap->dm_asSegs[i].ds_nAddress == nAddress + i * PAGE_SIZE );
		CHECK( psMap->dm_asSegs[i].ds_nSize == PAGE_SIZE );
	}
	delete_dma_map( psMap );

	/* more pieces than the device takes */
	sLimits.dl_nMaxSegs = 2;
	psMap = create_dma_map( &sLimits );
	CHECK( load_dma_map( psMap, pMemory, 4 * PAGE_SIZE ) == -EFBIG );
	CHECK( psMap->dm_nSegs == 0 );
	CHECK( load_dma_map( psMap, pMemory, 2 * PAGE_SIZE ) == 0 );
	CHECK( psMap->dm_nSegs == 2 );
	delete_dma_map( psMap );

	/* the largest piece */
	sLimits.dl_nBoundary = 0;
	sLimits.dl_nMaxSegs = 16;
	sLimits.dl_nMaxSegSize = 1024;
	psMap = create_dma_map( &sLimits );
	CHECK( load_dma_map( psMap, pMemory + 512, PAGE_SIZE ) == 0 );
	CHECK( psMap->dm_nSegs == 4 );
	for ( i = 0; i < 4; i++ )
	{
		CHECK( psMap->dm_asSegs[i].ds_nAddress == nAddress + 512 + i * 1024 );
		CHECK( psMap->dm_asSegs[i].ds_nSize == 1024 );
	}
	delete_dma_map( psMap );

	/* memory the device cannot reach, and memory that is not the kernel's */
	sLimits.dl_nMaxSegSize = 0;
	sLimits.dl_nMaxAddress = 0xfffff;
	psMap = create_dma_map( &sLimits );
	CHECK( load_dma_map( psMap, pMemory, PAGE_SIZE ) == -ERANGE );
	sLimits.dl_nMaxAddress = 0;
	delete_dma_map( psMap );
	psMap = create_dma_map( &sLimits );
	CHECK( load_dma_map( psMap, ( void * )0x80000000, PAGE_SIZE ) == -EFAULT );
	CHECK( get_kernel_physical_address( ( void * )0x7ffff000, &nAddress ) == -EFAULT );
	delete_dma_map( psMap );

	sLimits.dl_nMaxSegs = 0;
	CHECK( create_dma_map( &sLimits ) == NULL );
	sLimits.dl_nMaxSegs = 1;
	sLimits.dl_nBoundary = 1024;
	CHECK( create_dma_map( &sLimits ) == NULL );

	free_dma_memory( pMemory, 4 * PAGE_SIZE );
}

status_t device_init( int nDeviceID )
{
	DMALimits_s sLimits = { .dl_nMaxSegs = 8 };
	DMAMap_s *psMap = create_dma_map( &sLimits );

	CHECK( psMap != NULL );
	if ( psMap != NULL )
	{
		test_memory();
		test_kmalloc( psMap );
		test_area( psMap );
		test_limits();
		delete_dma_map( psMap );
	}
	if ( g_nFailed == 0 )
	{
		printk( "dma_test: passed\n" );
	}
	else
	{
		printk( "dma_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
