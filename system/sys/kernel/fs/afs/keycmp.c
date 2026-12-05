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
