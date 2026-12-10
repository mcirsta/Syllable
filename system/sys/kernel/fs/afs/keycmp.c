/*
 *  AFS - The native AtheOS file-system
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of version 2 of the GNU Library General Public License
 *  as published by the Free Software Foundation.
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
#include <kernel/string.h>

#include "afs.h"
#include "btree.h"

/* Kernel code does not use the FPU, so float and double keys are compared
 * through their bit patterns. An IEEE value is a sign bit and a magnitude,
 * and the magnitude orders like an unsigned integer. Turning it into a
 * signed integer therefore gives the order of the numbers:
 *   - -0.0 and 0.0 are equal;
 *   - infinities are the largest magnitudes;
 *   - NaNs come after the infinity of their sign, ordered by their bits.
 */

/** Compare two float BTree keys
 * \param pKey1	The first key (4 octets, need not be aligned)
 * \param pKey2	The second key
 * \return 0 on equality, -1 if pKey1 is less than pKey2, 1 otherwise
 ****************************************************************************/
int bt_cmp_float_keys( const void *pKey1, const void *pKey2 )
{
	uint32 nBits1;
	uint32 nBits2;
	int32 nVal1;
	int32 nVal2;

	memcpy( &nBits1, pKey1, sizeof( nBits1 ) );
	memcpy( &nBits2, pKey2, sizeof( nBits2 ) );

	nVal1 = ( int32 )( nBits1 & 0x7fffffff );
	if( nBits1 & 0x80000000 )
	{
		nVal1 = -nVal1;
	}
	nVal2 = ( int32 )( nBits2 & 0x7fffffff );
	if( nBits2 & 0x80000000 )
	{
		nVal2 = -nVal2;
	}

	if( nVal1 == nVal2 )
	{
		return( 0 );
	}
	return( ( nVal1 < nVal2 ) ? -1 : 1 );
}

/** Compare two double BTree keys
 * \param pKey1	The first key (8 octets, need not be aligned)
 * \param pKey2	The second key
 * \return 0 on equality, -1 if pKey1 is less than pKey2, 1 otherwise
 ****************************************************************************/
int bt_cmp_double_keys( const void *pKey1, const void *pKey2 )
{
	uint64 nBits1;
	uint64 nBits2;
	int64 nVal1;
	int64 nVal2;

	memcpy( &nBits1, pKey1, sizeof( nBits1 ) );
	memcpy( &nBits2, pKey2, sizeof( nBits2 ) );

	nVal1 = ( int64 )( nBits1 & 0x7fffffffffffffffULL );
	if( nBits1 & 0x8000000000000000ULL )
	{
		nVal1 = -nVal1;
	}
	nVal2 = ( int64 )( nBits2 & 0x7fffffffffffffffULL );
	if( nBits2 & 0x8000000000000000ULL )
	{
		nVal2 = -nVal2;
	}

	if( nVal1 == nVal2 )
	{
		return( 0 );
	}
	return( ( nVal1 < nVal2 ) ? -1 : 1 );
}

/** Compare two keys of an index
 * \par Description:
 * A key of an index is the value of an attribute followed by the number
 * of the inode that has it, as an int64: the tree takes a key once, and
 * many files have the same value. The keys are ordered by the value, and
 * those of one value by the inode number. The value is an int32, an int64,
 * a float or a double, or for e_KeyTypeIndexString bytes, which are
 * ordered as unsigned.
 * \par Note:
 * All trees keyed on something else than e_KeyTypeString are indexes.
 * \par Warning:
 * \param nType		The type of the keys (e_KeyType*)
 * \param pKey1		The first key to compare
 * \param nKey1Size	The size of the first key in octets
 * \param pKey2		The second key to compare
 * \param nKey2Size	The size of the second key in octets
 * \return 0 on equality, negative if pKey1 is less than pKey2, positive otherwise
 * \sa
 ****************************************************************************/
int afs_cmp_index_keys( int nType, const void *pKey1, int nKey1Size, const void *pKey2, int nKey2Size )
{
	const uint8 *pnKey1 = pKey1;
	const uint8 *pnKey2 = pKey2;
	const int nSize1 = nKey1Size - 8;
	const int nSize2 = nKey2Size - 8;
	int nFixed = 0;
	int nRes = 0;
	int64 nInode1;
	int64 nInode2;
	int i;

	switch( nType )
	{
	case e_KeyTypeInt32:
	case e_KeyTypeFloat:
		nFixed = 4;
		break;
	case e_KeyTypeInt64:
	case e_KeyTypeDouble:
		nFixed = 8;
		break;
	}
	/* no index has such a key */
	if( nSize1 < 0 || nSize2 < 0 || ( nFixed != 0 && ( nSize1 != nFixed || nSize2 != nFixed ) ) )
	{
		return( nKey1Size - nKey2Size );
	}
	switch( nType )
	{
	case e_KeyTypeInt32:
		{
			int32 nVal1;
			int32 nVal2;

			memcpy( &nVal1, pKey1, 4 );
			memcpy( &nVal2, pKey2, 4 );
			nRes = ( nVal1 < nVal2 ) ? -1 : ( nVal1 > nVal2 );
			break;
		}
	case e_KeyTypeInt64:
		{
			int64 nVal1;
			int64 nVal2;

			memcpy( &nVal1, pKey1, 8 );
			memcpy( &nVal2, pKey2, 8 );
			nRes = ( nVal1 < nVal2 ) ? -1 : ( nVal1 > nVal2 );
			break;
		}
	case e_KeyTypeFloat:
		nRes = bt_cmp_float_keys( pKey1, pKey2 );
		break;
	case e_KeyTypeDouble:
		nRes = bt_cmp_double_keys( pKey1, pKey2 );
		break;
	default:
		for( i = 0; i < nSize1 && i < nSize2 && nRes == 0; ++i )
		{
			nRes = ( int )pnKey1[i] - ( int )pnKey2[i];
		}
		if( nRes == 0 )
		{
			nRes = nSize1 - nSize2;
		}
		break;
	}
	if( nRes != 0 )
	{
		return( nRes );
	}
	memcpy( &nInode1, pnKey1 + nSize1, 8 );
	memcpy( &nInode2, pnKey2 + nSize2, 8 );
	return( ( nInode1 < nInode2 ) ? -1 : ( nInode1 > nInode2 ) );
}
