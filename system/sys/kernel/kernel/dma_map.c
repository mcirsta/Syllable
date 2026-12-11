/*
 *  The Syllable kernel
 *  Memory that a device reads and writes by itself (DMA), 32-bit PC
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public
 *  License along with this program; if not, write to the Free
 *  Software Foundation, Inc., 59 Temple Place - Suite 330, Boston,
 *  MA 02111-1307, USA
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/malloc.h>
#include <kernel/dma_map.h>
#include <macros.h>

#include "inc/areas.h"
#include "inc/mman.h"

/*
 * On a 32-bit PC every device reaches all the memory the kernel uses, and
 * nothing stands between a device and memory. A map only has to find the
 * physical pages behind a buffer. See <kernel/dma_map.h> for what the calls
 * mean on other machines.
 */

/**
 * Finds the physical address behind an address of the kernel.
 * \ingroup DriverAPI
 * \param pAddress the address. Its memory must stay allocated and locked
 *     in place during the call and for as long as the result is used:
 *     kmalloc() memory and a fully locked area of the kernel are.
 * \param pnAddress where the physical address is stored.
 * \return 0, or <code>-EFAULT</code> if the address is not one of the
 *     kernel or no page is there.
 */
status_t get_kernel_physical_address( const void* pAddress, uint64* pnAddress )
{
	uintptr_t nAddress = ( uintptr_t )pAddress;
	pgd_t *pPgd;
	pte_t *pPte;

	if ( nAddress > AREA_LAST_KERNEL_ADDRESS )
	{
		return ( -EFAULT );
	}
	pPgd = pgd_offset( g_psKernelSeg, nAddress );
	if ( PGD_PAGE( *pPgd ) == 0 )
	{
		return ( -EFAULT );
	}
	pPte = pte_offset( pPgd, nAddress );
	if ( !PTE_ISPRESENT( *pPte ) )
	{
		return ( -EFAULT );
	}
	*pnAddress = PTE_PAGE( *pPte ) | ( nAddress & ~PAGE_MASK );
	return ( 0 );
}

/**
 * Allocates memory that a device and its driver share.
 * \ingroup DriverAPI
 * \param psLimits what the device can take, or NULL. Only the highest
 *     address counts here: the memory is in one piece.
 * \param nSize the size in bytes. Whole pages are taken.
 * \param nAlign the alignment of the memory, a power of 2 of at most
 *     PAGE_SIZE.
 * \param pnAddress where the physical address is stored.
 * \return the memory, cleared, or NULL.
 */
void* alloc_dma_memory( const DMALimits_s* psLimits, size_t nSize, size_t nAlign, uint64* pnAddress )
{
	int nPages = ( nSize + PAGE_SIZE - 1 ) / PAGE_SIZE;
	uint32 nMemory;

	if ( nSize == 0 || nAlign > PAGE_SIZE || ( nAlign & ( nAlign - 1 ) ) != 0 )
	{
		return ( NULL );
	}
	/* Pages of the kernel are mapped where they are: the address of the
	   memory is its physical address too. */
	nMemory = get_free_pages( nPages, MEMF_CLEAR );
	if ( nMemory == 0 )
	{
		return ( NULL );
	}
	if ( psLimits != NULL && psLimits->dl_nMaxAddress != 0 &&
	     ( uint64 )nMemory + nPages * PAGE_SIZE - 1 > psLimits->dl_nMaxAddress )
	{
		free_pages( nMemory, nPages );
		return ( NULL );
	}
	*pnAddress = nMemory;
	return ( ( void * )nMemory );
}

/**
 * Frees memory from alloc_dma_memory().
 * \ingroup DriverAPI
 * \param nSize the size that was asked for.
 */
void free_dma_memory( void* pMemory, size_t nSize )
{
	free_pages( ( uint32 )pMemory, ( nSize + PAGE_SIZE - 1 ) / PAGE_SIZE );
}

/**
 * Creates a map, which lists the physical pieces of one buffer at a time.
 * \ingroup DriverAPI
 * \param psLimits what the device can take. dl_nMaxSegs must be set.
 * \return the map, or NULL.
 * \sa load_dma_map(), delete_dma_map()
 */
DMAMap_s* create_dma_map( const DMALimits_s* psLimits )
{
	DMAMap_s *psMap;

	if ( psLimits->dl_nMaxSegs < 1 || ( psLimits->dl_nBoundary & ( psLimits->dl_nBoundary - 1 ) ) != 0 ||
	     ( psLimits->dl_nBoundary != 0 && psLimits->dl_nBoundary < PAGE_SIZE ) )
	{
		return ( NULL );
	}
	psMap = kmalloc( sizeof( DMAMap_s ) + psLimits->dl_nMaxSegs * sizeof( DMASegment_s ), MEMF_KERNEL | MEMF_OKTOFAIL );
	if ( psMap == NULL )
	{
		return ( NULL );
	}
	psMap->dm_sLimits = *psLimits;
	psMap->dm_nSegs = 0;
	return ( psMap );
}

void delete_dma_map( DMAMap_s* psMap )
{
	kfree( psMap );
}

/**
 * Lists the physical pieces of a buffer in a map, for one transfer.
 * \ingroup DriverAPI
 * \par Note:
 * Pages that follow each other in physical memory are one piece, unless
 * the device's limits cut it. Nothing is copied on this machine, so a
 * buffer that does not fit the limits is an error.
 * \param pBuffer memory of the kernel that stays allocated and locked in
 *     place until unload_dma_map().
 * \return 0; <code>-EFAULT</code> if the buffer is not such memory;
 *     <code>-EFBIG</code> if it is in more pieces than the device takes;
 *     <code>-ERANGE</code> if a piece is above the device's highest
 *     address. The map is empty after an error.
 * \sa sync_dma_map(), unload_dma_map()
 */
status_t load_dma_map( DMAMap_s* psMap, const void* pBuffer, size_t nSize )
{
	const DMALimits_s *psLimits = &psMap->dm_sLimits;
	uintptr_t nVirtual = ( uintptr_t )pBuffer;
	DMASegment_s *psSeg = NULL;
	status_t nError;

	psMap->dm_nSegs = 0;
	while ( nSize > 0 )
	{
		uint64 nAddress;
		size_t nLen = min( nSize, PAGE_SIZE - ( nVirtual & ~PAGE_MASK ) );

		nError = get_kernel_physical_address( ( void * )nVirtual, &nAddress );
		if ( nError < 0 )
		{
			goto error;
		}
		if ( psLimits->dl_nMaxAddress != 0 && nAddress + nLen - 1 > psLimits->dl_nMaxAddress )
		{
			nError = -ERANGE;
			goto error;
		}
		if ( psSeg != NULL && psSeg->ds_nAddress + psSeg->ds_nSize == nAddress &&
		     ( psLimits->dl_nMaxSegSize == 0 || psSeg->ds_nSize + nLen <= psLimits->dl_nMaxSegSize ) &&
		     ( psLimits->dl_nBoundary == 0 || ( nAddress & ( psLimits->dl_nBoundary - 1 ) ) != 0 ) )
		{
			psSeg->ds_nSize += nLen;
		}
		else
		{
			/* A piece never grows past a page here, so the largest piece
			   only has to be checked when it is smaller than that. */
			if ( psLimits->dl_nMaxSegSize != 0 && nLen > psLimits->dl_nMaxSegSize )
			{
				nLen = psLimits->dl_nMaxSegSize;
			}
			if ( psMap->dm_nSegs == psLimits->dl_nMaxSegs )
			{
				nError = -EFBIG;
				goto error;
			}
			psSeg = &psMap->dm_asSegs[psMap->dm_nSegs++];
			psSeg->ds_nAddress = nAddress;
			psSeg->ds_nSize = nLen;
		}
		nVirtual += nLen;
		nSize -= nLen;
	}
	return ( 0 );
error:
	psMap->dm_nSegs = 0;
	return ( nError );
}
