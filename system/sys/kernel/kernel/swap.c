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
#include <inc/bcache.h>
#include <inc/swap.h>
#include <vfs/vfs.h>

/* Slot numbers are page aligned and tagged in non-present entries. Slot
 * zero is reserved. The area table lock protects slots and page tables. */
#define SWAP_PAGES ( 64 * 1024 * 1024 / PAGE_SIZE )
#define SWAP_BLOCK 1024
#define SWAP_FILE "/boot/syllable.swp"

typedef struct
{
	off_t nStart;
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
#endif

/* The file is unlinked and held open. Its extents cannot be changed by
 * another program. Never publish a short read or discard a failed write. */
static int transfer_page( uint32_t nEntry, uint32_t nPage, bool bWrite )
{
	int nOffset = ( nEntry & ~SWAP_TAG ) / SWAP_BLOCK;
	int nLeft = PAGE_SIZE / SWAP_BLOCK;
	char *pData = ( char * )nPage;

	for ( int i = 0; i < g_nRuns; ++i )
	{
		SwapRun_s *psRun = &g_pasRuns[i];
		if ( nOffset >= psRun->nCount )
		{
			nOffset -= psRun->nCount;
			continue;
		}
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
	unlock_and_suspend_ex( g_hSwapDone, g_hAreaTableSema, SEM_NOSIG, INFINITE_TIMEOUT );
	LOCK( g_hAreaTableSema );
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
	nError = transfer_page( nEntry, nPage, false );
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

static int evict_page( MemArea_s *psArea, uintptr_t nAddress )
{
	pte_t *pPte = area_entry( psArea, nAddress );
	pte_t sOld = *pPte;
	uint32_t nPage = PTE_PAGE( sOld );
	uint32_t nEntry;
	int nError;

	if ( !PTE_ISPRESENT( sOld ) || nPage == 0 || nPage == ( uintptr_t )g_sSysBase.ex_pNullPage ||
		PAGE_NR( nPage ) >= g_sSysBase.ex_nTotalPageCount ||
		atomic_read( &g_psFirstPage[PAGE_NR( nPage )].p_nCount ) != 1 )
		return -EBUSY;
	nEntry = reserve_slot();
	if ( nEntry == 0 )
		return -ENOSPC;

	/* Stop all CPUs accessing the page before starting the disk write.
	 * Keep its physical reference until the whole page is on disk. */
	begin_io( psArea );
	PTE_VALUE( *pPte ) = nEntry;
	if ( flush_tlb_global() )
	{
		UNLOCK( g_hAreaTableSema );
		nError = transfer_page( nEntry, nPage, true );
		LOCK( g_hAreaTableSema );
	}
	else
		nError = -EIO;
	pPte = area_entry( psArea, nAddress );
	kassertw( !PTE_ISPRESENT( *pPte ) && PTE_PAGE( *pPte ) == nEntry );
	if ( nError < 0 )
	{
		*pPte = restrict_area_page( psArea, sOld );
		flush_tlb_global();
		free_swap_page( nEntry );
	}
	else
	{
		do_free_pages( nPage, 1 );
		++g_sSwap.si_nPageOut;
	}
	finish_io( psArea );
	return nError;
}

#ifdef SYLLABLE_SWAP_TEST
/* Only for the test image. Target a page of the calling process and run
 * the ordinary I/O path. Operation 0 reports the number of used slots. */
int sys_swap_test( uintptr_t nAddress, int nOperation )
{
	MemContext_s *psCtx = CURRENT_PROC->tc_psMemSeg;
	int nError = -EBUSY;

	LOCK( g_hAreaTableSema );
	if ( !g_bSwapReady || g_psFailIO != NULL )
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
	if ( nOperation == 2 || nOperation == 3 )
		g_psFailIO = CURRENT_THREAD;
	if ( nOperation == 1 || nOperation == 2 )
		nError = evict_page( psArea, nAddress );
	else if ( nOperation == 3 )
	{
		pte_t sEntry = *area_entry( psArea, nAddress );
		if ( !PTE_ISPRESENT( sEntry ) && ( PTE_PAGE( sEntry ) & SWAP_TAG ) )
			nError = swap_in( psArea, nAddress );
	}
	if ( g_psFailIO == CURRENT_THREAD )
		g_psFailIO = NULL;
out:
	UNLOCK( g_hAreaTableSema );
	return nError;
}
#endif

/* Start the next search where this one stopped. Keep only the handle and
 * address between searches, never a pointer into an unlocked page table. */
void reclaim_swap_page( void )
{
	static area_id hCursor = -1;
	static uintptr_t nCursor;
	area_id hArea;

	LOCK( g_hAreaTableSema );
	if ( !g_bSwapReady || g_sSwap.si_nFreeSize == 0 )
		goto out;
	hArea = hCursor;
	for ( int i = 0; i < 2; ++i )
	{
		if ( hArea < 0 )
			hArea = MArray_GetNextIndex( &g_sAreas, -1 );
		while ( hArea >= 0 )
		{
			MemArea_s *psArea = MArray_GetObj( &g_sAreas, hArea );
			if ( psArea != NULL && can_evict( psArea ) )
			{
				uintptr_t nAddr = psArea->a_nStart;
				if ( hArea == hCursor && nCursor > nAddr )
					nAddr = nCursor;
				for ( ; nAddr <= psArea->a_nEnd && nAddr != 0; nAddr += PAGE_SIZE )
				{
					pte_t *pPte = area_entry( psArea, nAddr );
					if ( !PTE_ISPRESENT( *pPte ) )
						continue;
					if ( PTE_ISACCESSED( *pPte ) )
					{
						pte_clear_bits( pPte, PTE_ACCESSED );
						continue;
					}
					hCursor = hArea;
					nCursor = nAddr + PAGE_SIZE;
					if ( evict_page( psArea, nAddr ) != -EBUSY )
						goto out;
				}
			}
			hArea = MArray_GetNextIndex( &g_sAreas, hArea );
		}
		hCursor = -1;
	}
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
static int map_swap_file( File_s *psFile )
{
	Inode_s *psInode = psFile->f_psInode;
	fs_info sInfo;
	int nSize = SWAP_PAGES * PAGE_SIZE;
	int nDevice = -1;
	int nCache = atomic_read( &g_sSysBase.ex_nBlockCacheSize );

	if ( strcmp( psInode->i_psVolume->v_psFSDesc->fs_zName, "afs" ) != 0 ||
		psInode->i_psOperations->rfsstat( psInode->i_psVolume->v_pFSData, &sInfo ) < 0 ||
		sInfo.fi_block_size != SWAP_BLOCK || sInfo.fi_free_blocks <= nSize / SWAP_BLOCK )
		return -EINVAL;
	if ( write_pos_p( psFile, nSize - 1, "", 1 ) != 1 )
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
	/* AFS fills the gap with zeroes through the block cache. Finish those
	 * writes before direct page I/O and give back the extra cache space. */
	for ( int i = 0; i < g_nRuns; ++i )
		if ( flush_cache_blocks( nDevice, g_pasRuns[i].nStart, g_pasRuns[i].nCount ) < 0 )
			return -EIO;
	int nGrowth = atomic_read( &g_sSysBase.ex_nBlockCacheSize ) - nCache;
	if ( nGrowth > 4 * 1024 * 1024 )
		shrink_block_cache( nGrowth - 4 * 1024 * 1024 );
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
	g_nDevice = map_swap_file( psFile );
	put_fd( psFile );
	if ( g_nDevice < 0 )
		goto fail;
	g_panReferences = kmalloc( SWAP_PAGES * sizeof( uint32_t ), MEMF_KERNEL | MEMF_CLEAR );
	if ( g_panReferences == NULL )
		goto fail;
	g_hSwapDone = create_semaphore( "swap_done", 0, 0 );
	if ( g_hSwapDone < 0 )
		goto fail;
	g_sSwap.si_nTotSize = g_sSwap.si_nFreeSize = ( SWAP_PAGES - 1 ) * PAGE_SIZE;
	g_nSwapFile = nFile;
	g_bSwapReady = true;
	printk( "swap: ready, %lu private pages\n", SWAP_PAGES - 1 );
	return;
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
	while ( g_nSwapIO != 0 )
		wait_for_swap();
	UNLOCK( g_hAreaTableSema );
	printk( "swap: %d pages out, %d pages in\n", g_sSwap.si_nPageOut, g_sSwap.si_nPageIn );
	close( g_nSwapFile );
	g_nSwapFile = -1;
}
