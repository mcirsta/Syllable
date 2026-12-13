
/*
 *  linux/mm/kmalloc.c
 *
 *  Copyright (C) 1991, 1992  Linus Torvalds & Roger Wolff.
 *
 *  Written by R.E. Wolff Sept/Oct '93.
 *
 * Modified by Alex Bligh (alex@cconcepts.co.uk) 4 Apr 1994 to use multiple
 * pages. So for 'page' throughout, read 'area'.
 *
 * Largely rewritten.. Linus
 *
 * Adapted to AtheOS by Kurt Skauen
 *
 */

#include <kernel/types.h>
#include <kernel/spinlock.h>
#include <kernel/smp.h>
#include <kernel/stdlib.h>
#include <kernel/kdebug.h>
#include <posix/errno.h>

#include <inc/scheduler.h>
#include <inc/sysbase.h>
#include <kernel/kasan.h>

SPIN_LOCK( g_sMemSpinLock, "kmalloc_lock" );


/* Define this if you want slow routines that try to trip errors */
#undef SADISTIC_KMALLOC

/* Private flags. */

static const uint32_t MF_USED = 0xffaa0055;
static const uint32_t MF_DMA  = 0xff00aa55;
static const uint32_t MF_FREE = 0x0055ffaa;

/*
 * Much care has gone into making these routines in this file reentrant.
 *
 * The fancy bookkeeping of nbytesmalloced and the like are only used to
 * report them to the user (oooohhhhh, aaaaahhhhh....) are not
 * protected by cli(). (If that goes wrong. So what?)
 *
 * These routines restore the interrupt status to allow calling with ints
 * off.
 */

/*
 * A block header. This is in front of every malloc-block, whether free or not.
 */
struct block_header
{
	unsigned long bh_flags;
	union
	{
		unsigned long ubh_length;
		struct block_header *fbh_next;
	} vp;
};


#define bh_length vp.ubh_length
#define bh_next   vp.fbh_next
#define BH(p) ((struct block_header *)(p))


/*
 * The page descriptor is at the front of every page that malloc has in use.
 */
struct page_descriptor
{
	struct page_descriptor *next;
	struct block_header *firstfree;
	int order;
	int nfree;
};


#define PAGE_DESC(p) ((struct page_descriptor *)(((unsigned long)(p)) & PAGE_MASK))


/*
 * A size descriptor describes a specific class of malloc sizes.
 * Each class of sizes has its own freelist.
 */
struct size_descriptor
{
	struct page_descriptor *firstfree;
	struct page_descriptor *dmafree;	/* DMA-able memory */
	int nblocks;

	int nmallocs;
	int nfrees;
	int nbytesmalloced;
	int npages;
	unsigned long gfporder;	/* number of pages in the area required */
};

/*
 * For now it is unsafe to allocate bucket sizes between n and
 * n-sizeof(page_descriptor) where n is PAGE_SIZE * any power of two
 *
 * The blocksize and sizes arrays _must_ match!
 */
#if PAGE_SIZE == 4096
static const unsigned int blocksize[] = {
	32,
	64,
	128,
#ifdef SYLLABLE_KASAN
	/* Blocks at multiples of 8, which KASAN's shadow can describe. */
	248,
	504,
	1016,
#else
	252,
	508,
	1020,
#endif
	2040,
	4096 - 16,
	8192 - 16,
	16384 - 16,
	32768 - 16,
	65536 - 16,
	131072 - 16,
	131072 * 2 - 16,
	131072 * 4 - 16,

	131072 * 8 - 16,
	131072 * 16 - 16,
	131072 * 32 - 16,
	131072 * 64 - 16,
	131072 * 128 - 16,

	0
};

static struct size_descriptor sizes[] = {
	{NULL, NULL, 127, 0, 0, 0, 0, 0},
	{NULL, NULL, 63, 0, 0, 0, 0, 0},
	{NULL, NULL, 31, 0, 0, 0, 0, 0},
	{NULL, NULL, 16, 0, 0, 0, 0, 0},
	{NULL, NULL, 8, 0, 0, 0, 0, 0},
	{NULL, NULL, 4, 0, 0, 0, 0, 0},
	{NULL, NULL, 2, 0, 0, 0, 0, 0},
	{NULL, NULL, 1, 0, 0, 0, 0, 0},
	{NULL, NULL, 1, 0, 0, 0, 0, 1},
	{NULL, NULL, 1, 0, 0, 0, 0, 2},
	{NULL, NULL, 1, 0, 0, 0, 0, 3},
	{NULL, NULL, 1, 0, 0, 0, 0, 4},
	{NULL, NULL, 1, 0, 0, 0, 0, 5},
	{NULL, NULL, 1, 0, 0, 0, 0, 6},
	{NULL, NULL, 1, 0, 0, 0, 0, 7},

	{NULL, NULL, 1, 0, 0, 0, 0, 8},
	{NULL, NULL, 1, 0, 0, 0, 0, 9},
	{NULL, NULL, 1, 0, 0, 0, 0, 10},
	{NULL, NULL, 1, 0, 0, 0, 0, 11},
	{NULL, NULL, 1, 0, 0, 0, 0, 12},
	{NULL, NULL, 0, 0, 0, 0, 0, 0}
};
#elif PAGE_SIZE == 8192
static const unsigned int blocksize[] = {
	64,
	128,
	248,
	504,
	1016,
	2040,
	4080,
	8192 - 32,
	16384 - 32,
	32768 - 32,
	65536 - 32,
	131072 - 32,
	262144 - 32,
	0
};

struct size_descriptor sizes[] = {
	{NULL, NULL, 127, 0, 0, 0, 0, 0},
	{NULL, NULL, 63, 0, 0, 0, 0, 0},
	{NULL, NULL, 31, 0, 0, 0, 0, 0},
	{NULL, NULL, 16, 0, 0, 0, 0, 0},
	{NULL, NULL, 8, 0, 0, 0, 0, 0},
	{NULL, NULL, 4, 0, 0, 0, 0, 0},
	{NULL, NULL, 2, 0, 0, 0, 0, 0},
	{NULL, NULL, 1, 0, 0, 0, 0, 0},
	{NULL, NULL, 1, 0, 0, 0, 0, 1},
	{NULL, NULL, 1, 0, 0, 0, 0, 2},
	{NULL, NULL, 1, 0, 0, 0, 0, 3},
	{NULL, NULL, 1, 0, 0, 0, 0, 4},
	{NULL, NULL, 1, 0, 0, 0, 0, 5},
	{NULL, NULL, 0, 0, 0, 0, 0, 0}
};
#else
#error you need to make a version for your pagesize
#endif

#define NBLOCKS(order)          (sizes[order].nblocks)
#define BLOCKSIZE(order)        (blocksize[order])
#define AREASIZE(order)		(PAGE_SIZE<<(sizes[order].gfporder))

#ifdef SYLLABLE_KASAN
/* KASAN (kernel/kasan.c): a block is its header, KASAN's record of it, the
 * memory it gives and a redzone; the header and the record are the redzone
 * before it. 40 bytes, as 8 without KASAN, keep the memory at 8 past a
 * multiple of 16, which Thread_s counts on. */
#define KASAN_LEFT	( sizeof( struct block_header ) + sizeof( KasanBlock_s ) )

static void *kasan_give_block( struct block_header *psHeader, size_t nBlockSize, size_t nSize );
#endif

/*
 * Create a small cache of page allocations: this helps a bit with
 * those pesky 8kB+ allocations for NFS when we're temporarily
 * out of memory..
 *
 * This is a _truly_ small cache, we just cache one single page
 * order (for orders 0, 1 and 2, that is  4, 8 and 16kB on x86).
 */
#define MAX_CACHE_ORDER		3
struct page_descriptor *kmalloc_cache[MAX_CACHE_ORDER];

static inline struct page_descriptor *get_kmalloc_pages( unsigned long priority, unsigned long order, int dma )
{
	uint32 nPtr;
	int nRetryCount = 0;

	for ( ;; )
	{
		nPtr = get_free_pages(  /* priority, */ ( 1 << order ), dma | MEMF_CLEAR );
		if ( ( priority & MEMF_NOBLOCK ) || nPtr != 0 )
		{
			if ( nPtr != 0 )
			{
				atomic_add( &g_sSysBase.ex_nKernelMemPages, ( 1 << order ) );
			}
			break;
		}
		if ( shrink_caches( ( 1 << order ) * PAGE_SIZE ) == 0 && ( priority & MEMF_OKTOFAIL ) )
		{
			break;
		}
		if ( nRetryCount++ > 100 )
		{
			if ( nRetryCount % 10 == 0 )
			{
				printk( "get_kmalloc_pages( %d ) retried %d times\n", ( 1 << order ), nRetryCount );
			}
		}
	}

	return ( ( struct page_descriptor * )nPtr );
}

static inline void free_kmalloc_pages( struct page_descriptor *page, unsigned long order, int dma )
{
	if ( !dma && order < MAX_CACHE_ORDER )
	{
		page = ( struct page_descriptor * )atomic_swap( ( int * )( kmalloc_cache + order ), ( int )page );
		if ( !page )
		{
			return;
		}
	}
	atomic_sub( &g_sSysBase.ex_nKernelMemPages, ( 1 << order ) );

	free_pages( ( unsigned long )page, ( 1 << order ) );
}

void init_kmalloc( void )
{
	int order;
	
	memset( kmalloc_cache, 0, sizeof( kmalloc_cache ) );

/*
 * Check the static info array. Things will blow up terribly if it's
 * incorrect. This is a late "compile time" check.....
 */
	for ( order = 0; BLOCKSIZE( order ); order++ )
	{
		if ( ( NBLOCKS( order ) * BLOCKSIZE( order ) + sizeof( struct page_descriptor ) ) > AREASIZE( order ) )
		{
			printk( "Cannot use %d bytes out of %d in order = %d block mallocs\n", ( int )( NBLOCKS( order ) * BLOCKSIZE( order ) + sizeof( struct page_descriptor ) ), ( int )AREASIZE( order ), BLOCKSIZE( order ) );
			panic( "This only happens if someone messes with kmalloc" );
		}
	}
//      return start_mem;
}


/*
 * Ugh, this is ugly, but we want the default case to run
 * straight through, which is why we have the ugly goto's
 */
void *kmalloc( size_t size, int priority )
{
	unsigned long flags;
	unsigned long type;
	int order, dma;
	struct block_header *p;
	struct page_descriptor *page, **pg;
	struct size_descriptor *bucket = sizes;

	if ( CURRENT_THREAD != NULL && CURRENT_THREAD->tr_nNumLockedCacheBlocks > 0 && ( priority & MEMF_NOBLOCK ) == 0 )
	{
		//printk( "Error: kmalloc() attempt to alloc memory while holding %d cache blocks locked. Could may lead to deadlock\n", CURRENT_THREAD->tr_nNumLockedCacheBlocks );
		//trace_stack( 0, NULL );
	}
	/* Get order */
	order = 0;
	{
		unsigned int realsize = size + sizeof( struct block_header );

#ifdef SYLLABLE_KASAN
		/* KASAN's record, then the memory, then a redzone. */
		realsize = KASAN_LEFT + ( ( size + KASAN_GRANULE - 1 ) & ~( KASAN_GRANULE - 1 ) ) + kasan_kmalloc_redzone( size );
		if ( realsize < size )
		{
			realsize = ~0U;
		}
#endif

		// kmalloc() is inefficient for allocations >= 128K
		//if ( realsize > BLOCKSIZE( 12 ) )
		//{
		//	printk( "Warning: kmalloc() of oversized block (%d bytes). Could cause fragmentation problems\n", size );
		//	trace_stack( 0, NULL );
		//}

		for ( ;; )
		{
			int ordersize = BLOCKSIZE( order );

			if ( realsize <= ordersize )
				break;
			order++;
			bucket++;
			if ( ordersize )
				continue;
			printk( "kmalloc of too large a block (%d bytes).\n", ( int )size );
			return NULL;
		}
	}

	dma = 0;
	type = MF_USED;
	pg = &bucket->firstfree;

#ifndef __ATHEOS__
	if ( priority & GFP_DMA )
	{
		dma = 1;
		type = MF_DMA;
		pg = &bucket->dmafree;
	}
#endif

/* Sanity check... */

	flags = spinlock_disable( &g_sMemSpinLock );
	page = *pg;
	if ( !page )
		goto no_bucket_page;

	p = page->firstfree;

	if ( p->bh_flags != MF_FREE )
		goto not_free_on_freelist;

      found_it:
	page->firstfree = p->bh_next;

	page->nfree--;
	if ( !page->nfree )
		*pg = page->next;

	spinunlock_enable( &g_sMemSpinLock, flags );
	bucket->nmallocs++;
	bucket->nbytesmalloced += size;
	p->bh_flags = type;	/* As of now this block is officially in use */
	p->bh_length = size;

	atomic_add( &g_sSysBase.ex_nKernelMemSize, size );
#ifdef SYLLABLE_KASAN
	return ( kasan_give_block( p, BLOCKSIZE( order ), size ) );
#else
	memset( p +1, 0, size );
	return ( p +1 );	/* Pointer arithmetic: increments past header */
#endif


      no_bucket_page:
	/*
	 * If we didn't find a page already allocated for this
	 * bucket size, we need to get one..
	 *
	 * This can be done with ints on: it is private to this invocation
	 */
	spinunlock_enable( &g_sMemSpinLock, flags );

	{
		int i, sz;

		/* sz is the size of the blocks we're dealing with */
		sz = BLOCKSIZE( order );

		page = get_kmalloc_pages( priority, bucket->gfporder, dma );
		if ( !page )
			goto no_free_page;
	      found_cached_page:
		bucket->npages++;
		kasan_poison( page, AREASIZE( order ), KASAN_KMALLOC_REDZONE );

		page->order = order;
		/* Loop for all but last block: */
		i = ( page->nfree = bucket->nblocks ) - 1;
		p = BH( page + 1 );

		while ( i > 0 )
		{
			i--;
			p->bh_flags = MF_FREE;
			p->bh_next = BH( ( ( long )p )+sz );
			p = p->bh_next;
		}
		/* Last block: */
		p->bh_flags = MF_FREE;
		p->bh_next = NULL;

		p = BH( page + 1 );
	}

	/*
	 * Now we're going to muck with the "global" freelist
	 * for this size: this should be uninterruptible
	 */
	flags = spinlock_disable( &g_sMemSpinLock );
	page->next = *pg;
	*pg = page;
	goto found_it;


      no_free_page:
	/*
	 * No free pages, check the kmalloc cache of
	 * pages to see if maybe we have something available
	 */
	if ( !dma && bucket->gfporder < MAX_CACHE_ORDER )
	{
		page = ( struct page_descriptor * )atomic_swap( ( int * )( kmalloc_cache + bucket->gfporder ), ( int )page );
		if ( page )
		{
			goto found_cached_page;
		}
	}
	return NULL;


      not_free_on_freelist:
	spinunlock_enable( &g_sMemSpinLock, flags );
	printk( "Problem: block on freelist at %08lx isn't free.\n", ( long )p );
	printk( "%p\n%p\n%p\n", __builtin_return_address( 0 ), __builtin_return_address( 1 ), __builtin_return_address( 2 ) );
	return NULL;
}

static int do_kfree( void *__ptr )
{
	int dma;
	unsigned long flags;
	unsigned int order;
	struct page_descriptor *page, **pg;
	struct size_descriptor *bucket;

	if ( !__ptr )
		goto null_kfree;
#define ptr ((struct block_header *) __ptr)
	page = PAGE_DESC( ptr );
	__ptr = ptr - 1;
	if ( ~PAGE_MASK & ( unsigned long )page->next )
		goto bad_order;
	order = page->order;
	if ( order >= sizeof( sizes ) / sizeof( sizes[0] ) )
		goto bad_order;
	bucket = sizes + order;
	dma = 0;
	pg = &bucket->firstfree;

	if ( ptr->bh_flags == MF_DMA )
	{
		dma = 1;
		ptr->bh_flags = MF_USED;
		pg = &bucket->dmafree;
	}

	if ( ptr->bh_flags != MF_USED )
	{
		goto bad_order;
	}
	flags = spinlock_disable( &g_sMemSpinLock );	
	ptr->bh_flags = MF_FREE;	/* As of now this block is officially free */

	atomic_sub( &g_sSysBase.ex_nKernelMemSize, ptr->bh_length );

	bucket->nfrees++;
	bucket->nbytesmalloced -= ptr->bh_length;

	ptr->bh_next = page->firstfree;
	page->firstfree = ptr;
	if ( !page->nfree++ )
	{
		// Page went from full to one free block: put it on the freelist.
		if ( bucket->nblocks == 1 )
			goto free_page;
		page->next = *pg;
		*pg = page;
	}
	// If page is completely free, free it
	if ( page->nfree == bucket->nblocks )
	{
		for ( ;; )
		{
			struct page_descriptor *tmp = *pg;

			if ( !tmp )
			{
				goto not_on_freelist;
			}
			if ( tmp == page )
			{
				break;
			}
			pg = &tmp->next;
		}
		*pg = page->next;
	      free_page:
		bucket->npages--;
		free_kmalloc_pages( page, bucket->gfporder, dma );
	}

	spinunlock_enable( &g_sMemSpinLock, flags );
	
      null_kfree:
	return ( 0 );

      bad_order:
	printk( "kfree of non-kmalloced memory: %p, next= %p, order=%d\n", ptr + 1, page->next, page->order );
	return ( -EINVAL );

      not_on_freelist:
	printk( "Ooops. page %p doesn't show on freelist.\n", page );
	spinunlock_enable( &g_sMemSpinLock, flags );
	return ( -EINVAL );
}

#ifdef SYLLABLE_KASAN

/* Freed blocks wait here, the oldest first, before kmalloc() may give them
 * again, so that a use after kfree() finds them freed: as many as fill a
 * 32nd of the memory. */
static KasanBlock_s *g_psQuarantineFirst = NULL;
static KasanBlock_s *g_psQuarantineLast = NULL;
static size_t g_nQuarantineSize = 0;
SPIN_LOCK( g_sQuarantineLock, "kasan_quarantine" );


static void *kasan_give_block( struct block_header *psHeader, size_t nBlockSize, size_t nSize )
{
	KasanBlock_s *psBlock = ( KasanBlock_s * )( psHeader + 1 );
	uint8 *pMemory = ( uint8 * )( psBlock + 1 );
	size_t nRounded = ( nSize + KASAN_GRANULE - 1 ) & ~( KASAN_GRANULE - 1 );
	Thread_s *psThread = CURRENT_THREAD;

	kasan_poison( psHeader, KASAN_LEFT, KASAN_KMALLOC_REDZONE );
	kasan_unpoison( pMemory, nSize );
	kasan_poison( pMemory + nRounded, nBlockSize - KASAN_LEFT - nRounded, KASAN_KMALLOC_REDZONE );

	psBlock->kb_nSize = nSize;
	psBlock->kb_nBlockSize = nBlockSize;
	psBlock->kb_nAllocStack = kasan_save_stack( 2 );
	psBlock->kb_nFreeStack = 0;
	psBlock->kb_hAllocThread = ( psThread != NULL ) ? psThread->tr_hThreadID : -1;
	psBlock->kb_hFreeThread = -1;
	psBlock->kb_psNext = NULL;
	psBlock->kb_nState = KASAN_BLOCK_USED;

	memset( pMemory, 0, nSize );
	return ( pMemory );
}


int __kfree( void *pMemory )
{
	KasanBlock_s *psBlock;
	KasanBlock_s *psOld = NULL;
	struct block_header *psHeader;
	Thread_s *psThread = CURRENT_THREAD;
	uint32 nState;
	uint32 nFlags;

	if ( pMemory == NULL )
	{
		return ( 0 );
	}
	psBlock = ( KasanBlock_s * )pMemory - 1;
	psHeader = ( struct block_header * )psBlock - 1;
	if ( ( ( uintptr_t )pMemory & ( KASAN_GRANULE - 1 ) ) != 0 || *kasan_shadow( psBlock ) != KASAN_KMALLOC_REDZONE ||
	     ( psBlock->kb_nState != KASAN_BLOCK_USED && psBlock->kb_nState != KASAN_BLOCK_FREED ) )
	{
		kasan_report_bad_free( pMemory, NULL );
		return ( 0 );
	}
	nState = atomic_swap( ( int * )&psBlock->kb_nState, KASAN_BLOCK_FREED );
	if ( nState != KASAN_BLOCK_USED || psHeader->bh_flags != MF_USED )
	{
		kasan_report_bad_free( pMemory, psBlock );
		return ( 0 );
	}

	psBlock->kb_nFreeStack = kasan_save_stack( 1 );
	psBlock->kb_hFreeThread = ( psThread != NULL ) ? psThread->tr_hThreadID : -1;
	memset( pMemory, KASAN_FREED_BYTE, psBlock->kb_nSize );
	kasan_poison( pMemory, psBlock->kb_nSize, KASAN_KMALLOC_FREE );

	/* Into the quarantine; the oldest out of it while it is too full. */
	nFlags = spinlock_disable( &g_sQuarantineLock );
	psBlock->kb_psNext = NULL;
	if ( g_psQuarantineLast != NULL )
	{
		g_psQuarantineLast->kb_psNext = psBlock;
	}
	else
	{
		g_psQuarantineFirst = psBlock;
	}
	g_psQuarantineLast = psBlock;
	g_nQuarantineSize += psBlock->kb_nBlockSize;
	while ( g_nQuarantineSize > g_sSysBase.ex_nTotalPageCount * ( PAGE_SIZE / 32 ) && g_psQuarantineFirst != NULL )
	{
		KasanBlock_s *psOldest = g_psQuarantineFirst;

		g_psQuarantineFirst = psOldest->kb_psNext;
		if ( g_psQuarantineFirst == NULL )
		{
			g_psQuarantineLast = NULL;
		}
		g_nQuarantineSize -= psOldest->kb_nBlockSize;
		psOldest->kb_psNext = psOld;
		psOld = psOldest;
	}
	spinunlock_enable( &g_sQuarantineLock, nFlags );

	while ( psOld != NULL )
	{
		KasanBlock_s *psNext = psOld->kb_psNext;

		do_kfree( psOld );	/* the header is just before the record */
		psOld = psNext;
	}
	return ( 0 );
}

#else

int __kfree( void *__ptr )
{
	return ( do_kfree( __ptr ) );
}

#endif
