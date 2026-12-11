/*
 *  Making an empty FAT file system: the format operation of the fatfs driver
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU General Public License as
 *  published by the Free Software Foundation; either version 2 of the
 *  License, or (at your option) any later version.
 */

#include <posix/fcntl.h>
#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <macros.h>
#include <kernel/unistd.h>
#include <kernel/malloc.h>
#include <kernel/string.h>
#include <kernel/device.h>
#include <kernel/stat.h>
#include <kernel/time.h>
#include <kernel/filesystem.h>

#include <posix/errno.h>
#include <posix/ioctl.h>
#include <kernel/ioctl.h>

#include "format.h"

/*
 * FAT16 up to 512 MiB, FAT32 above, with the cluster sizes of Microsoft's
 * "FAT: General Overview of On-Disk Format", which is what other systems
 * expect. Sectors are 512 bytes.
 */
#define SECTOR		512
#define ZERO_CHUNK	( 64 * 1024 )

static void put16( uint8 *p, uint32 v )
{
	p[0] = v;
	p[1] = v >> 8;
}

static void put32( uint8 *p, uint32 v )
{
	p[0] = v;
	p[1] = v >> 8;
	p[2] = v >> 16;
	p[3] = v >> 24;
}

static int fat_sectors_per_cluster( uint32 nSectors, bool bFat32 )
{
	if( !bFat32 )
	{
		if( nSectors <= 8400 )
			return 0;	/* too small for FAT16 */
		if( nSectors <= 32680 )
			return 2;
		if( nSectors <= 262144 )
			return 4;
		if( nSectors <= 524288 )
			return 8;
		return 16;
	}
	if( nSectors <= 16777216 )
		return 8;
	if( nSectors <= 33554432 )
		return 16;
	if( nSectors <= 67108864 )
		return 32;
	return 64;
}

static int fat_zero( int nDev, off_t nPos, off_t nLen, uint8 *pZero )
{
	while( nLen > 0 )
	{
		size_t nNow = nLen > ZERO_CHUNK ? ZERO_CHUNK : nLen;
		ssize_t nDone = write_pos( nDev, nPos, pZero, nNow );

		if( nDone != ( ssize_t )nNow )
			return nDone < 0 ? nDone : -EIO;
		nPos += nNow;
		nLen -= nNow;
	}
	return 0;
}

/* the volume name as FAT keeps it: 11 characters, upper case, padded */
static void fat_label( uint8 *pDst, const char *pzName )
{
	int i;

	memset( pDst, ' ', 11 );
	if( pzName == NULL || pzName[0] == '\0' )
	{
		memcpy( pDst, "NO NAME    ", 11 );
		return;
	}
	for( i = 0; i < 11 && pzName[i] != '\0'; i++ )
	{
		char c = pzName[i];

		if( c >= 'a' && c <= 'z' )
			c -= 'a' - 'A';
		pDst[i] = c;
	}
}

int fatfs_initialize( const char *pzDevPath, const char *pzVolName, void *pArgs, size_t nArgLen )
{
	device_geometry sGeo;
	struct stat sStat;
	uint8 *pZero = NULL;
	uint8 *pSec = NULL;
	off_t nSize;
	uint32 nSectors;
	uint32 nReserved;
	uint32 nRootSectors;
	uint32 nFatSectors;
	uint32 nClusters;
	uint32 nVolId;
	uint32 nTmp1, nTmp2;
	uint32 nData;
	int nSpc;
	bool bFat32;
	int nDev;
	int nError;
	int i;

	( void )pArgs;
	( void )nArgLen;

	nDev = open( pzDevPath, O_RDWR );
	if( nDev < 0 )
	{
		printk( "fatfs: format: cannot open %s (%d)\n", pzDevPath, nDev );
		return nDev;
	}
	if( ioctl( nDev, IOCTL_GET_DEVICE_GEOMETRY, &sGeo ) >= 0 )
	{
		if( sGeo.bytes_per_sector != SECTOR )
		{
			printk( "fatfs: format: %s has %u-byte sectors, only 512 is made\n", pzDevPath, sGeo.bytes_per_sector );
			nError = -EINVAL;
			goto out;
		}
		nSize = sGeo.sector_count * sGeo.bytes_per_sector;
	}
	else if( fstat( nDev, &sStat ) >= 0 && S_ISREG( sStat.st_mode ) )
		nSize = sStat.st_size;
	else
	{
		printk( "fatfs: format: no size for %s\n", pzDevPath );
		nError = -EINVAL;
		goto out;
	}
	if( nSize / SECTOR > 0xffffffffLL )
	{
		nError = -EFBIG;
		goto out;
	}
	nSectors = nSize / SECTOR;
	bFat32 = nSectors > 1048576;
	nSpc = fat_sectors_per_cluster( nSectors, bFat32 );
	if( nSpc == 0 )
	{
		printk( "fatfs: format: %s is too small for FAT16\n", pzDevPath );
		nError = -EINVAL;
		goto out;
	}

	/* the FAT size, by Microsoft's formula */
	nReserved = bFat32 ? 32 : 1;
	nRootSectors = bFat32 ? 0 : ( 512 * 32 ) / SECTOR;
	nTmp1 = nSectors - ( nReserved + nRootSectors );
	nTmp2 = 256 * nSpc + 2;
	if( bFat32 )
		nTmp2 /= 2;
	nFatSectors = ( nTmp1 + nTmp2 - 1 ) / nTmp2;
	nData = nReserved + 2 * nFatSectors + nRootSectors;
	nClusters = ( nSectors - nData ) / nSpc;
	if( ( !bFat32 && ( nClusters < 4085 || nClusters > 65524 ) ) || ( bFat32 && nClusters < 65525 ) )
	{
		printk( "fatfs: format: %u clusters do not make a FAT%d\n", nClusters, bFat32 ? 32 : 16 );
		nError = -EINVAL;
		goto out;
	}

	pZero = kmalloc( ZERO_CHUNK, MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAILHACK );
	pSec = kmalloc( SECTOR, MEMF_KERNEL | MEMF_OKTOFAILHACK );
	if( pZero == NULL || pSec == NULL )
	{
		nError = -ENOMEM;
		goto out;
	}

	/* the reserved sectors, both FATs, the FAT16 root directory, and the
	 * FAT32 root directory's cluster */
	nError = fat_zero( nDev, 0, ( off_t )( nData + ( bFat32 ? nSpc : 0 ) ) * SECTOR, pZero );
	if( nError < 0 )
		goto out;

	/* the boot sector */
	nVolId = ( uint32 )get_real_time() ^ ( uint32 )( get_system_time() >> 10 );
	memset( pSec, 0, SECTOR );
	pSec[0] = 0xeb;
	pSec[1] = bFat32 ? 0x58 : 0x3c;
	pSec[2] = 0x90;
	memcpy( pSec + 3, "SYLLABLE", 8 );
	put16( pSec + 11, SECTOR );
	pSec[13] = nSpc;
	put16( pSec + 14, nReserved );
	pSec[16] = 2;
	put16( pSec + 17, bFat32 ? 0 : 512 );
	put16( pSec + 19, !bFat32 && nSectors < 65536 ? nSectors : 0 );
	pSec[21] = 0xf8;
	put16( pSec + 22, bFat32 ? 0 : nFatSectors );
	put16( pSec + 24, 63 );
	put16( pSec + 26, 255 );
	put32( pSec + 28, 0 );
	put32( pSec + 32, !bFat32 && nSectors < 65536 ? 0 : nSectors );
	if( bFat32 )
	{
		put32( pSec + 36, nFatSectors );
		put32( pSec + 44, 2 );	/* the root directory's cluster */
		put16( pSec + 48, 1 );	/* FSInfo */
		put16( pSec + 50, 6 );	/* the boot sector's copy */
		pSec[64] = 0x80;
		pSec[66] = 0x29;
		put32( pSec + 67, nVolId );
		fat_label( pSec + 71, pzVolName );
		memcpy( pSec + 82, "FAT32   ", 8 );
	}
	else
	{
		pSec[36] = 0x80;
		pSec[38] = 0x29;
		put32( pSec + 39, nVolId );
		fat_label( pSec + 43, pzVolName );
		memcpy( pSec + 54, "FAT16   ", 8 );
	}
	pSec[510] = 0x55;
	pSec[511] = 0xaa;
	if( write_pos( nDev, 0, pSec, SECTOR ) != SECTOR || ( bFat32 && write_pos( nDev, 6 * SECTOR, pSec, SECTOR ) != SECTOR ) )
	{
		nError = -EIO;
		goto out;
	}

	if( bFat32 )
	{
		memset( pSec, 0, SECTOR );
		put32( pSec, 0x41615252 );
		put32( pSec + 484, 0x61417272 );
		put32( pSec + 488, nClusters - 1 );	/* free: all but the root */
		put32( pSec + 492, 3 );			/* the next free cluster */
		put32( pSec + 508, 0xaa550000 );
		if( write_pos( nDev, 1 * SECTOR, pSec, SECTOR ) != SECTOR || write_pos( nDev, 7 * SECTOR, pSec, SECTOR ) != SECTOR )
		{
			nError = -EIO;
			goto out;
		}
	}

	/* the first FAT sector of both FATs: the media byte, an end mark, and
	 * on FAT32 the end of the root directory's chain */
	memset( pSec, 0, SECTOR );
	if( bFat32 )
	{
		put32( pSec, 0x0ffffff8 );
		put32( pSec + 4, 0x0fffffff );
		put32( pSec + 8, 0x0fffffff );
	}
	else
	{
		put16( pSec, 0xfff8 );
		put16( pSec + 2, 0xffff );
	}
	for( i = 0; i < 2; i++ )
	{
		if( write_pos( nDev, ( off_t )( nReserved + i * nFatSectors ) * SECTOR, pSec, SECTOR ) != SECTOR )
		{
			nError = -EIO;
			goto out;
		}
	}

	/* the volume name, as the root directory's first entry */
	memset( pSec, 0, SECTOR );
	fat_label( pSec, pzVolName );
	pSec[11] = 0x08;
	if( write_pos( nDev, ( off_t )( nReserved + 2 * nFatSectors ) * SECTOR, pSec, SECTOR ) != SECTOR )
	{
		nError = -EIO;
		goto out;
	}
	nError = 0;
out:
	if( pZero != NULL )
		kfree( pZero );
	if( pSec != NULL )
		kfree( pSec );
	close( nDev );
	return nError;
}
