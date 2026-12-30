/*
 *  The AtheOS kernel
 *  Copyright (C) 1999 - 2001 Kurt Skauen
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include <kernel/types.h>
#include <kernel/time.h>
#include <kernel/semaphore.h>
#include <kernel/bcache.h>
#include <kernel/areas.h>
#include <kernel/tlb.h>
#include <kernel/pgroups.h>
#include <kernel/fcntl.h>
#include <kernel/stat.h>
#include <kernel/stdlib.h>
#include <kernel/malloc.h>
#include <kernel/kdebug.h>
#include <posix/errno.h>
#include <posix/unistd.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/sysbase.h>
#include <inc/mman.h>
#include <inc/areas.h>
#include <kernel/ioctl.h>
#include <kernel/threads.h>
#include <kernel/schedule.h>
#include <inc/bcache.h>
#include <inc/swap.h>
#include <vfs/vfs.h>

/* Slot numbers are page aligned and tagged in non-present entries. Slot
 * zero is reserved. The area table lock protects slots and page tables. */
#define SWAP_PAGES ( 64 * 1024 * 1024 / PAGE_SIZE )
#define SWAP_BLOCK 1024
#define SWAP_BATCH 8
#define SWAP_FILE "/boot/syllable.swp"

typedef struct
{
	off_t nStart;
	int nOffset;
	int nCount;
} SwapRun_s;

static SwapRun_s *g_pasRuns;
static int g_nRuns;
static int g_nDevice;
static uint32_t *g_panReferences;
static uint32_t g_nNextSlot;
static sem_id g_hSwapDone;
static SwapInfo_s g_sSwap;
static int g_nSwapFile = -1;
static sem_id g_hPressure;
static thread_id g_hPager;
static bool g_bReclaiming;
static int g_nTarget;
static int g_nWaiters;
static char *g_pBatch;
int g_nSwapLow;
bool g_bSwapReady;
int g_nSwapIO;

static uint32_t reserve_slot( void )
{
	if ( g_sSwap.si_nFreeSize == 0 )
		return 0;
	do
	{
		if ( ++g_nNextSlot == SWAP_PAGES )
			g_nNextSlot = 1;
	}
	while ( g_panReferences[g_nNextSlot] != 0 );
	g_panReferences[g_nNextSlot] = 1;
	g_sSwap.si_nFreeSize -= PAGE_SIZE;
	return SWAP_TAG | ( g_nNextSlot << PAGE_SHIFT );
}

static uint32_t slot_index( uint32_t nEntry )
{
	uint32_t nIndex = ( nEntry & ~SWAP_TAG ) >> PAGE_SHIFT;

	kassertw( ( nEntry & SWAP_TAG ) && nIndex > 0 && nIndex < SWAP_PAGES );
	kassertw( g_panReferences[nIndex] > 0 );
	return nIndex;
}

void dup_swap_page( uint32_t nEntry )
{
	++g_panReferences[slot_index( nEntry )];
}

void free_swap_page( uint32_t nEntry )
{
	if ( --g_panReferences[slot_index( nEntry )] == 0 )
		g_sSwap.si_nFreeSize += PAGE_SIZE;
}

#ifdef SYLLABLE_SWAP_TEST
static Thread_s *g_psFailIO;
static char g_anTestBatch[SWAP_BATCH * PAGE_SIZE];
static bool g_bTestBatch;
#endif

/* The file is unlinked and held open. Its extents cannot be changed by
 * another program. Never publish a short read or discard a failed write. */
static int transfer_pages( uint32_t nEntry, char *pData, int nPages, bool bWrite )
{
	int nOffset = ( nEntry & ~SWAP_TAG ) / SWAP_BLOCK;
	int nLeft = nPages * ( PAGE_SIZE / SWAP_BLOCK );
	int nFirst = 0, nLast = g_nRuns;

	while ( nFirst + 1 < nLast )
	{
		int i = ( nFirst + nLast ) / 2;
		if ( g_pasRuns[i].nOffset > nOffset )
			nLast = i;
		else
			nFirst = i;
	}
	nOffset -= g_pasRuns[nFirst].nOffset;
	for ( int i = nFirst; i < g_nRuns; ++i )
	{
		SwapRun_s *psRun = &g_pasRuns[i];
		int nCount = min( nLeft, psRun->nCount - nOffset );
		off_t nStart = psRun->nStart + nOffset;
		ssize_t nBytes = bWrite ? write_phys_blocks( g_nDevice, nStart, pData, nCount, SWAP_BLOCK )
		                         : read_phys_blocks( g_nDevice, nStart, pData, nCount, SWAP_BLOCK );
#ifdef SYLLABLE_SWAP_TEST
		/* Treat the transfer as short, even on a working test disk. */
		if ( g_psFailIO == CURRENT_THREAD )
			return -EIO;
#endif
		if ( nBytes != nCount * SWAP_BLOCK )
			return -EIO;
		nLeft -= nCount;
		if ( nLeft == 0 )
			return 0;
		pData += nBytes;
		nOffset = 0;
	}
	return -EIO;
}

/* One transfer at a time in each anonymous area. Its I/O count pins the
 * page tables while the lock is dropped. Fork uses the area's wait queue. */
void wait_for_swap( void )
{
	++g_nWaiters;
	unlock_and_suspend_ex( g_hSwapDone, g_hAreaTableSema, SEM_NOSIG, INFINITE_TIMEOUT );
	LOCK( g_hAreaTableSema );
	--g_nWaiters;
}

static void begin_io( MemArea_s *psArea )
{
	++g_nSwapIO;
	atomic_inc( &psArea->a_nIOPages );
}

static void finish_io( MemArea_s *psArea )
{
	--g_nSwapIO;
	atomic_dec( &psArea->a_nIOPages );
	if ( psArea->a_psIOThreads != NULL )
		wake_up_queue( true, psArea->a_psIOThreads, 0, true );
	if ( g_nWaiters )
		wakeup_sem( g_hSwapDone, true );
}

static pte_t *area_entry( MemArea_s *psArea, uintptr_t nAddress )
{
	pgd_t *pPgd = pgd_offset( psArea->a_psContext, nAddress );
	return pte_offset( pPgd, nAddress );
}

/* Called with the area pinned. After a private fork each reader gets its
 * own frame. The remaining readers keep the slot until the last reference. */
static int restore_page( MemArea_s *psArea, uintptr_t nAddress )
{
	pte_t *pPte = area_entry( psArea, nAddress );
	uint32_t nEntry = PTE_PAGE( *pPte );
	uint32_t nPage = get_free_page( 0 );
	int nError;

	if ( nPage == 0 )
		return -ENOMEM;
	UNLOCK( g_hAreaTableSema );
	nError = transfer_pages( nEntry, ( char * )nPage, 1, false );
	LOCK( g_hAreaTableSema );

	pPte = area_entry( psArea, nAddress );
	if ( nError < 0 || psArea->a_bDeleted || PTE_ISPRESENT( *pPte ) || PTE_PAGE( *pPte ) != nEntry )
	{
		do_free_pages( nPage, 1 );
		return nError < 0 ? nError : -EFAULT;
	}

	pte_t sNew;
	PTE_VALUE( sNew ) = nPage | PTE_PRESENT | PTE_USER | PTE_WRITE;
	*pPte = restrict_area_page( psArea, sNew );
	flush_tlb_global();
	free_swap_page( nEntry );
	++g_sSwap.si_nPageIn;
	return 0;
}

int swap_in( MemArea_s *psArea, uintptr_t nAddress )
{
	int nError;

	if ( !g_bSwapReady )
		return -EIO;
	begin_io( psArea );
	nError = restore_page( psArea, nAddress );
	finish_io( psArea );
	return nError;
}

/* A shared clone needs a single physical page for each offset. Materialize
 * any private swap entries first, then repeat the grant and lifetime checks. */
int prepare_swap_clone( MemArea_s *psArea )
{
	bool bStarted = false;
	int nError = 0;

	if ( atomic_read( &psArea->a_nIOPages ) != 0 )
	{
		wait_for_swap();
		return -EAGAIN;
	}
	for ( uintptr_t nAddr = psArea->a_nStart; nAddr - 1 != psArea->a_nEnd; nAddr += PAGE_SIZE )
	{
		pte_t sEntry = *area_entry( psArea, nAddr );
		if ( PTE_ISPRESENT( sEntry ) || !( PTE_PAGE( sEntry ) & SWAP_TAG ) )
			continue;
		/* Do not drain the last 2 MiB to make a large area shareable. */
		if ( atomic_read( &g_sSysBase.ex_nFreePageCount ) < SWAP_RESERVE )
		{
			nError = -ENOMEM;
			break;
		}
		if ( !bStarted )
		{
			begin_io( psArea );
			bStarted = true;
		}
		nError = restore_page( psArea, nAddr );
		if ( nError < 0 )
			break;
	}
	if ( bStarted )
	{
		finish_io( psArea );
		return nError < 0 ? nError : -EAGAIN;
	}
	return 0;
}

static bool can_evict( MemArea_s *psArea )
{
	return psArea->a_nStart >= AREA_FIRST_USER_ADDRESS && !psArea->a_bDeleted && !psArea->a_psContext->mc_bBusy &&
		psArea->a_psFile == NULL && psArea->a_nLockMode == AREA_NO_LOCK &&
		DLIST_FIRST( &psArea->a_sGrants ) == NULL &&
		!( psArea->a_nProtection & ( AREA_KERNEL | AREA_REMAPPED | AREA_SHARED | AREA_WRCOMB ) ) &&
		psArea->a_psNextShared == psArea && atomic_read( &psArea->a_nRefCount ) == 1 &&
		atomic_read( &psArea->a_nIOPages ) == 0;
}

static bool private_frame( pte_t sEntry )
{
	uint32_t nPage = PTE_PAGE( sEntry );
	return PTE_ISPRESENT( sEntry ) && nPage && nPage != ( uintptr_t )g_sSysBase.ex_pNullPage &&
		PAGE_NR( nPage ) < g_sSysBase.ex_nTotalPageCount &&
		atomic_read( &g_psFirstPage[PAGE_NR( nPage )].p_nCount ) == 1;
}

/* Revoke a run in one area with one shootdown. A caller without a
 * staging buffer may only write one page directly from its frame. */
static int evict_pages( MemArea_s *psArea, uintptr_t nAddress, char *pBatch )
{
	pte_t asOld[SWAP_BATCH];
	int nCount = 0;
	uint32_t nFirst = 0;
	int nError = -EIO;

	while ( nCount < ( pBatch ? SWAP_BATCH : 1 ) )
	{
		uintptr_t nAddr = nAddress + nCount * PAGE_SIZE;
		if ( nAddr < nAddress || nAddr > psArea->a_nEnd )
			break;
		pte_t *pPte = area_entry( psArea, nAddr );
		if ( !private_frame( *pPte ) || ( nCount && PTE_ISACCESSED( *pPte ) ) )
			break;
		if ( nCount && ( g_nNextSlot + 1 == SWAP_PAGES || g_panReferences[g_nNextSlot + 1] ) )
			break;
		uint32_t nEntry = reserve_slot();
		if ( !nEntry )
			break;
		if ( !nCount )
			nFirst = nEntry;
		asOld[nCount++] = *pPte;
		PTE_VALUE( *pPte ) = nEntry;
	}
	if ( !nCount )
		return g_sSwap.si_nFreeSize ? -EBUSY : -ENOSPC;
	begin_io( psArea );
	if ( flush_tlb_global() )
	{
		UNLOCK( g_hAreaTableSema );
		char *pData = ( char * )PTE_PAGE( asOld[0] );
		if ( nCount > 1 )
		{
			pData = pBatch;
			for ( int i = 0; i < nCount; ++i )
				memcpy( pData + i * PAGE_SIZE, ( void * )PTE_PAGE( asOld[i] ), PAGE_SIZE );
		}
		nError = transfer_pages( nFirst, pData, nCount, true );
		LOCK( g_hAreaTableSema );
	}
	/* Keep every frame until the entire write succeeds, even when it
	 * crossed an extent boundary and only the last transfer failed. */
	for ( int i = 0; i < nCount; ++i )
	{
		pte_t *pPte = area_entry( psArea, nAddress + i * PAGE_SIZE );
		uint32_t nEntry = nFirst + i * PAGE_SIZE;
		kassertw( !PTE_ISPRESENT( *pPte ) && PTE_PAGE( *pPte ) == nEntry );
		if ( nError < 0 )
		{
			*pPte = restrict_area_page( psArea, asOld[i] );
			free_swap_page( nEntry );
		}
		else
			do_free_pages( PTE_PAGE( asOld[i] ), 1 );
	}
	if ( nError < 0 )
		flush_tlb_global();
	else
		g_sSwap.si_nPageOut += nCount;
	finish_io( psArea );
	return nError < 0 ? nError : nCount;
}

#ifdef SYLLABLE_SWAP_TEST
/* Only for the test image. Target a page of the calling process and run
 * the ordinary I/O path. Operation 0 reports the number of used slots. */
int sys_swap_test( uintptr_t nAddress, int nOperation )
{
	MemContext_s *psCtx = CURRENT_PROC->tc_psMemSeg;
	int nError = -EBUSY;

	LOCK( g_hAreaTableSema );
	if ( !g_bSwapReady || g_psFailIO != NULL || g_bTestBatch )
		goto out;
	if ( nOperation == 0 )
	{
		nError = ( g_sSwap.si_nTotSize - g_sSwap.si_nFreeSize ) / PAGE_SIZE;
		goto out;
	}
	int i = find_area( psCtx, nAddress );
	if ( i < 0 )
		goto out;
	MemArea_s *psArea = psCtx->mc_apsAreas[i];
	if ( nAddress > psArea->a_nEnd || !can_evict( psArea ) )
		goto out;
	if ( nOperation == 2 || nOperation == 3 || nOperation == 4 )
		g_psFailIO = CURRENT_THREAD;
	if ( nOperation == 1 || nOperation == 2 )
	{
		nError = evict_pages( psArea, nAddress, NULL );
		if ( nError > 0 )
			nError = 0;
	}
	else if ( nOperation == 3 )
	{
		pte_t sEntry = *area_entry( psArea, nAddress );
		if ( !PTE_ISPRESENT( sEntry ) && ( PTE_PAGE( sEntry ) & SWAP_TAG ) )
			nError = swap_in( psArea, nAddress );
	}
	else if ( nOperation == 4 || nOperation == 5 )
	{
		g_bTestBatch = true;
		for ( int i = 0; i < SWAP_BATCH; ++i )
		{
			uintptr_t nAddr = nAddress + i * PAGE_SIZE;
			if ( nAddr < nAddress || nAddr > psArea->a_nEnd )
				break;
			pte_clear_bits( area_entry( psArea, nAddr ), PTE_ACCESSED );
		}
		nError = evict_pages( psArea, nAddress, g_anTestBatch );
		g_bTestBatch = false;
	}
	if ( g_psFailIO == CURRENT_THREAD )
		g_psFailIO = NULL;
out:
	UNLOCK( g_hAreaTableSema );
	return nError;
}
#endif

/* g_bReclaiming serializes the pager and the one-page fallback. Bound
 * each search under the area lock and look up the handle again after
 * dropping it. Stop after wrapping and two more fruitless sweeps. */
static bool reclaim_batch( int *pnWraps, char *pBatch )
{
	static area_id hArea = -1;
	static uintptr_t nCursor;
	int nBudget = 256;

	if ( g_sSwap.si_nFreeSize == 0 )
		return false;
	if ( hArea < 0 )
		hArea = MArray_GetNextIndex( &g_sAreas, -1 );
	while ( hArea >= 0 )
	{
		if ( --nBudget <= 0 )
			return true;
		MemArea_s *psArea = MArray_GetObj( &g_sAreas, hArea );
		if ( psArea && can_evict( psArea ) )
		{
			nCursor = max( nCursor, psArea->a_nStart );
			while ( nCursor && nCursor <= psArea->a_nEnd )
			{
				if ( --nBudget <= 0 )
					return true;
				uintptr_t nAddr = nCursor;
				pte_t *pPte = area_entry( psArea, nAddr );
				nCursor += PAGE_SIZE;
				if ( !private_frame( *pPte ) )
					continue;
				if ( PTE_ISACCESSED( *pPte ) )
				{
					pte_clear_bits( pPte, PTE_ACCESSED );
					continue;
				}
				int nDone = evict_pages( psArea, nAddr, pBatch );
				if ( nDone < 0 )
					return false;
				nCursor = nAddr + nDone * PAGE_SIZE;
				*pnWraps = 0;
				if ( nCursor == 0 )
					hArea = MArray_GetNextIndex( &g_sAreas, hArea );
				return true;
			}
		}
		nCursor = 0;
		hArea = MArray_GetNextIndex( &g_sAreas, hArea );
	}
	return ++*pnWraps < 3;
}

static int swap_worker( void *pData )
{
	for ( ;; )
	{
		LOCK( g_hPressure );
		LOCK( g_hAreaTableSema );
		int nWraps = 0;
		bool bCache = true;
		while ( g_bSwapReady && atomic_read( &g_sSysBase.ex_nFreePageCount ) < g_nTarget )
		{
			/* Never hold the area lock while taking the block cache lock. */
			UNLOCK( g_hAreaTableSema );
			if ( bCache )
				bCache = reclaim_clean_cache() > 0;
			LOCK( g_hAreaTableSema );
			if ( !g_bSwapReady || atomic_read( &g_sSysBase.ex_nFreePageCount ) >= g_nTarget )
				break;
			/* Let a foreground read finish. Skipping its busy area can
			 * otherwise trigger a full sweep for every fault. */
			if ( g_nSwapIO )
				wait_for_swap();
			else if ( !bCache && !reclaim_batch( &nWraps, g_pBatch ) )
				break;
		}
		g_bReclaiming = false;
		bool bStop = !g_bSwapReady;
		if ( g_nWaiters )
			wakeup_sem( g_hSwapDone, true );
		UNLOCK( g_hAreaTableSema );
		if ( bStop )
			return 0;
	}
}

/* Coalesce pressure notifications. A foreground read can use the lower
 * half of the reserve. Cut a pending refill short rather than alternating
 * a long series of writes with reads of the same anonymous area. */
void request_swap( uintptr_t nAddress )
{
	int nFloor = g_nSwapLow / 2;
	bool bRead = false;

	LOCK( g_hAreaTableSema );
	if ( !g_bSwapReady || atomic_read( &g_sSysBase.ex_nFreePageCount ) >= g_nSwapLow )
		goto out;
	pgd_t *pPgd = pgd_offset( CURRENT_PROC->tc_psMemSeg, nAddress );
	if ( nAddress >= AREA_FIRST_USER_ADDRESS && PGD_PAGE( *pPgd ) )
	{
		pte_t sEntry = *pte_offset( pPgd, nAddress );
		bRead = !PTE_ISPRESENT( sEntry ) && ( PTE_PAGE( sEntry ) & SWAP_TAG );
	}
	if ( bRead )
	{
		g_nTarget = nFloor;
		if ( atomic_read( &g_sSysBase.ex_nFreePageCount ) >= nFloor )
			goto out;
		if ( !g_bReclaiming )
		{
			/* Try one page here. Only the worker may continue scanning. */
			int nWraps = 0;
			g_bReclaiming = true;
			reclaim_batch( &nWraps, NULL );
			g_bReclaiming = false;
			if ( g_nWaiters )
				wakeup_sem( g_hSwapDone, true );
			if ( !g_bSwapReady || atomic_read( &g_sSysBase.ex_nFreePageCount ) >= nFloor )
				goto out;
		}
	}
	if ( !g_bReclaiming )
	{
		g_bReclaiming = true;
		g_nTarget = bRead ? nFloor : g_nSwapLow + g_nSwapLow / 4;
		UNLOCK( g_hPressure );
	}
	while ( g_bReclaiming && atomic_read( &g_sSysBase.ex_nFreePageCount ) < nFloor )
		wait_for_swap();
out:
	UNLOCK( g_hAreaTableSema );
}

int get_swap_info( SwapInfo_s *psInfo )
{
	*psInfo = g_sSwap;
	return 0;
}

/* Map only a fresh, fully allocated AFS file with the block size used by
 * the block cache below. Keep the kernel descriptor open for its lifetime. */
static int map_swap_file( File_s *psFile, int nFile )
{
	Inode_s *psInode = psFile->f_psInode;
	fs_info sInfo;
	int nSize = SWAP_PAGES * PAGE_SIZE;
	int nDevice = -1;

	if ( strcmp( psInode->i_psVolume->v_psFSDesc->fs_zName, "afs" ) != 0 ||
		psInode->i_psOperations->rfsstat( psInode->i_psVolume->v_pFSData, &sInfo ) < 0 ||
		sInfo.fi_block_size != SWAP_BLOCK || sInfo.fi_free_blocks <= nSize / SWAP_BLOCK )
		return -EINVAL;
	if ( ioctl( nFile, IOCTL_RESERVE_SWAP, &nSize ) < 0 )
		return -ENOSPC;

	for ( int nPass = 0; nPass < 2; ++nPass )
	{
		int nRuns = 0;
		int nLeft = nSize / SWAP_BLOCK;
		while ( nLeft > 0 )
		{
			off_t nStart;
			int nCount;
			int nDev = get_file_blocks_p( psFile, nSize / SWAP_BLOCK - nLeft, nLeft, &nStart, &nCount );

			if ( nDev < 0 || ( nDevice >= 0 && nDevice != nDev ) || nCount <= 0 || nCount > nLeft || nStart <= 0 )
				return -EIO;
			nDevice = nDev;
			if ( nPass == 1 )
			{
				if ( nRuns >= g_nRuns )
					return -EIO;
				g_pasRuns[nRuns].nStart = nStart;
				g_pasRuns[nRuns].nOffset = nSize / SWAP_BLOCK - nLeft;
				g_pasRuns[nRuns].nCount = nCount;
			}
			++nRuns;
			nLeft -= nCount;
		}
		if ( nPass == 0 )
		{
			g_nRuns = nRuns;
			g_pasRuns = kmalloc( sizeof( SwapRun_s ) * nRuns, MEMF_KERNEL );
			if ( g_pasRuns == NULL )
				return -ENOMEM;
		}
		else if ( nRuns != g_nRuns )
			return -EIO;
	}
	/* Drain any outstanding writes from previous users of these blocks. */
	for ( int i = 0; i < g_nRuns; ++i )
		if ( flush_cache_blocks( nDevice, g_pasRuns[i].nStart, g_pasRuns[i].nCount ) < 0 )
			return -EIO;
	return nDevice;
}

void init_swapper( void )
{
	int nFile = open( SWAP_FILE, O_RDWR | O_CREAT | O_EXCL, 0600 );
	File_s *psFile;

	if ( nFile < 0 || unlink( SWAP_FILE ) < 0 )
		goto fail;
	psFile = get_fd( true, nFile );
	if ( psFile == NULL )
		goto fail;
	g_nDevice = map_swap_file( psFile, nFile );
	put_fd( psFile );
	if ( g_nDevice < 0 )
		goto fail;
	g_panReferences = kmalloc( SWAP_PAGES * sizeof( uint32_t ), MEMF_KERNEL | MEMF_CLEAR );
	if ( g_panReferences == NULL )
		goto fail;
	g_hSwapDone = create_semaphore( "swap_done", 0, 0 );
	if ( g_hSwapDone < 0 )
		goto fail;
	g_hPressure = create_semaphore( "swap_pressure", 0, 0 );
	if ( g_hPressure < 0 )
		goto fail_done;
	g_pBatch = kmalloc( SWAP_BATCH * PAGE_SIZE, MEMF_KERNEL | MEMF_OKTOFAIL );
	if ( !g_pBatch )
		goto fail_pressure;
	g_nSwapLow = max( 192, min( 512, g_sSysBase.ex_nTotalPageCount / 96 ) );
	g_hPager = spawn_kernel_thread( "pager", swap_worker, 0, DEFAULT_KERNEL_STACK, NULL );
	if ( g_hPager < 0 )
		goto fail_buffer;
	g_sSwap.si_nTotSize = g_sSwap.si_nFreeSize = ( SWAP_PAGES - 1 ) * PAGE_SIZE;
	g_nSwapFile = nFile;
	g_bSwapReady = true;
	wakeup_thread( g_hPager, false );
	printk( "swap: ready, %lu private pages\n", SWAP_PAGES - 1 );
	return;
fail_buffer:
	kfree( g_pBatch );
fail_pressure:
	delete_semaphore( g_hPressure );
fail_done:
	delete_semaphore( g_hSwapDone );
fail:
	if ( g_panReferences != NULL )
		kfree( g_panReferences );
	if ( g_pasRuns != NULL )
		kfree( g_pasRuns );
	if ( nFile >= 0 )
		close( nFile );
	printk( "swap: cannot prepare private AFS storage, disabled\n" );
}

/* Release the unlinked inode while its volume is still mounted. */
void shutdown_swapper( void )
{
	if ( g_nSwapFile < 0 )
		return;
	LOCK( g_hAreaTableSema );
	g_bSwapReady = false;
	UNLOCK( g_hAreaTableSema );
	UNLOCK( g_hPressure );
	wait_for_thread( g_hPager );
	LOCK( g_hAreaTableSema );
	while ( g_nSwapIO != 0 )
		wait_for_swap();
	UNLOCK( g_hAreaTableSema );
	printk( "swap: %d pages out, %d pages in\n", g_sSwap.si_nPageOut, g_sSwap.si_nPageIn );
	close( g_nSwapFile );
	g_nSwapFile = -1;
}
