/*
 *  The Syllable kernel
 *  Memory that a device reads and writes by itself (DMA)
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

#ifndef __F_KERNEL_DMA_MAP_H__
#define __F_KERNEL_DMA_MAP_H__

#include <kernel/types.h>

/*
 * Not <kernel/dma.h>, which is the DMA controller of the ISA bus.
 *
 * A device is given physical addresses. The address a driver holds is a
 * virtual one, and only for kmalloc() memory are the two the same. A driver
 * therefore never hands its own pointer to a device:
 *
 *  - memory that the device and the driver share for good (rings, tables)
 *    comes from alloc_dma_memory(), which gives both addresses;
 *  - a buffer that is handed to the device for one transfer is loaded into
 *    a map, which then lists the physical pieces the buffer is made of.
 *
 * A driver calls sync_dma_map() before the device uses a loaded buffer and
 * after it, and unload_dma_map() when the transfer is over. On a 32-bit PC
 * these two do nothing. On a machine where a device cannot reach all memory,
 * or where the processor's cache stands between the two, they are where the
 * copy or the flush is done: a driver that calls them needs no change there.
 */

/* What a device can take. A value of 0 means no limit. */
typedef struct
{
	uint64	dl_nMaxAddress;		/* the highest address the device can reach */
	size_t	dl_nMaxSegSize;		/* the largest piece */
	size_t	dl_nBoundary;		/* a piece does not cross a multiple of this (a power of 2, PAGE_SIZE or more) */
	int	dl_nMaxSegs;		/* the most pieces a buffer may be made of, at least 1 */
} DMALimits_s;

typedef struct
{
	uint64	ds_nAddress;		/* physical */
	size_t	ds_nSize;
} DMASegment_s;

typedef struct
{
	DMALimits_s	dm_sLimits;
	int		dm_nSegs;	/* pieces of the loaded buffer, 0 when none is loaded */
	DMASegment_s	dm_asSegs[];
} DMAMap_s;

/* sync_dma_map(): what is about to happen, or has happened */
enum
{
	DMA_BEFORE_READ,	/* the device is about to write into the buffer */
	DMA_AFTER_READ,
	DMA_BEFORE_WRITE,	/* the device is about to read the buffer */
	DMA_AFTER_WRITE
};

void*		alloc_dma_memory( const DMALimits_s* psLimits, size_t nSize, size_t nAlign, uint64* pnAddress );
void		free_dma_memory( void* pMemory, size_t nSize );

DMAMap_s*	create_dma_map( const DMALimits_s* psLimits );
void		delete_dma_map( DMAMap_s* psMap );
status_t	load_dma_map( DMAMap_s* psMap, const void* pBuffer, size_t nSize );

status_t	get_kernel_physical_address( const void* pAddress, uint64* pnAddress );

static inline void sync_dma_map( DMAMap_s* psMap, int nWhat )
{
}

static inline void unload_dma_map( DMAMap_s* psMap )
{
	psMap->dm_nSegs = 0;
}

#endif	/* __F_KERNEL_DMA_MAP_H__ */
