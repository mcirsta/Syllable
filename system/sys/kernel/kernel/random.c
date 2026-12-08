/*
 *  The Syllable kernel
 *  Random numbers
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

/*
 * One generator for the whole system: the ChaCha20 stream cipher, run with
 * a secret key. Every request gets the output of the cipher, and the first
 * block of that output becomes the key of the next request, so a key that
 * leaks tells nothing about numbers given out before.
 *
 * What makes the key secret is mixed into it before each request:
 * - the processor's own random numbers (RDRAND), where it has them;
 * - the times at which interrupts arrived, counted by the processor's
 *   cycle counter, which add_interrupt_randomness() collects;
 * - the cycle counter and the clock at the request itself.
 * New data is mixed in by XOR with the key, which the cipher then turns
 * into the next key, as arc4random() of OpenBSD does it.
 *
 * Nothing measures how much is unknown to an attacker: on a machine
 * without RDRAND the numbers of the first moments after start-up rest on
 * interrupt timing alone.
 */

#include <kernel/types.h>
#include <kernel/random.h>
#include <kernel/time.h>
#include <kernel/spinlock.h>
#include <kernel/string.h>

#include <inc/intel.h>

#define KEY_WORDS	8
#define BLOCK_WORDS	16

static uint32 g_anKey[KEY_WORDS];
static uint32 g_anIrqPool[KEY_WORDS];	/* interrupt times, mixed into the key at the next request */
static uint32 g_nIrqCount;
static bool g_bHasRdrand;

SPIN_LOCK( g_sRandomLock, "random_slock" );

#define ROTL( x, n )	( ( ( x ) << ( n ) ) | ( ( x ) >> ( 32 - ( n ) ) ) )
#define QUARTER_ROUND( a, b, c, d ) \
	a += b; d ^= a; d = ROTL( d, 16 ); \
	c += d; b ^= c; b = ROTL( b, 12 ); \
	a += b; d ^= a; d = ROTL( d, 8 ); \
	c += d; b ^= c; b = ROTL( b, 7 )

/** One block of ChaCha20 (RFC 8439) for a key and a block number; the nonce is 0. */
static void chacha_block( const uint32 *pnKey, uint32 nBlock, uint32 *pnOut )
{
	uint32 anIn[BLOCK_WORDS] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 };
	uint32 x[BLOCK_WORDS];
	int i;

	for ( i = 0; i < KEY_WORDS; ++i )
	{
		anIn[4 + i] = pnKey[i];
	}
	anIn[12] = nBlock;
	anIn[13] = anIn[14] = anIn[15] = 0;
	memcpy( x, anIn, sizeof( x ) );

	for ( i = 0; i < 10; ++i )
	{
		QUARTER_ROUND( x[0], x[4], x[8], x[12] );
		QUARTER_ROUND( x[1], x[5], x[9], x[13] );
		QUARTER_ROUND( x[2], x[6], x[10], x[14] );
		QUARTER_ROUND( x[3], x[7], x[11], x[15] );
		QUARTER_ROUND( x[0], x[5], x[10], x[15] );
		QUARTER_ROUND( x[1], x[6], x[11], x[12] );
		QUARTER_ROUND( x[2], x[7], x[8], x[13] );
		QUARTER_ROUND( x[3], x[4], x[9], x[14] );
	}
	for ( i = 0; i < BLOCK_WORDS; ++i )
	{
		pnOut[i] = x[i] + anIn[i];
	}
	memset( anIn, 0, sizeof( anIn ) );
	memset( x, 0, sizeof( x ) );
}

/** A random number of the processor. False if it has none to give now. */
static bool read_rdrand( uint32 *pnValue )
{
	uint8 bOk;
	int i;

	for ( i = 0; i < 10; ++i )
	{
		__asm__ __volatile__( "rdrand %%eax; setc %%dl" : "=a"( *pnValue ), "=d"( bOk ) );
		if ( bOk )
		{
			return ( true );
		}
	}
	return ( false );
}

/**
 * Fills a buffer with random numbers. Called with g_sRandomLock held.
 * \param pSeed if not NULL, nSeedSize bytes to mix into the key first.
 */
static void generate( uint8 *pBuffer, size_t nSize, const uint8 *pSeed, size_t nSeedSize )
{
	uint32 anNextKey[BLOCK_WORDS];
	uint32 anBlock[BLOCK_WORDS];
	uint64 nCycles = read_pentium_clock();
	bigtime_t nTime = get_real_time();
	uint32 nBlock = 1;
	uint32 nValue;
	size_t i;

	for ( i = 0; i < nSeedSize; ++i )
	{
		g_anKey[( i / 4 ) % KEY_WORDS] ^= ( uint32 )pSeed[i] << ( 8 * ( i % 4 ) );
	}
	for ( i = 0; i < KEY_WORDS; ++i )
	{
		g_anKey[i] ^= g_anIrqPool[i];
		if ( g_bHasRdrand && read_rdrand( &nValue ) )
		{
			g_anKey[i] ^= nValue;
		}
	}
	g_anKey[0] ^= ( uint32 )nCycles;
	g_anKey[1] ^= ( uint32 )( nCycles >> 32 );
	g_anKey[2] ^= ( uint32 )nTime;
	g_anKey[3] ^= ( uint32 )( nTime >> 32 );

	chacha_block( g_anKey, 0, anNextKey );
	while ( nSize > 0 )
	{
		size_t nPart = ( nSize < sizeof( anBlock ) ) ? nSize : sizeof( anBlock );

		chacha_block( g_anKey, nBlock++, anBlock );
		memcpy( pBuffer, anBlock, nPart );
		pBuffer += nPart;
		nSize -= nPart;
	}
	memcpy( g_anKey, anNextKey, sizeof( g_anKey ) );
	memset( anNextKey, 0, sizeof( anNextKey ) );
	memset( anBlock, 0, sizeof( anBlock ) );
}

/**
 * Fills a buffer with random numbers that are fit for keys. Never waits,
 * and may be called from an interrupt handler.
 */
void get_random_bytes( void *pBuffer, size_t nSize )
{
	int nFlags = spinlock_disable( &g_sRandomLock );

	generate( pBuffer, nSize, NULL, 0 );
	spinunlock_enable( &g_sRandomLock, nFlags );
}

/**
 * Mixes data that others cannot guess into the generator. Data that they
 * can guess does no harm.
 */
void add_randomness( const void *pData, size_t nSize )
{
	int nFlags = spinlock_disable( &g_sRandomLock );

	generate( NULL, 0, pData, nSize );
	spinunlock_enable( &g_sRandomLock, nFlags );
}

/**
 * Called for every hardware interrupt: notes when it came. It takes no
 * lock, as it only adds to numbers that nobody relies on being exact.
 */
void add_interrupt_randomness( int nIrqNum )
{
	uint32 *pnWord = &g_anIrqPool[g_nIrqCount++ % KEY_WORDS];
	uint32 nLow;

	rdtscl( nLow );
	*pnWord = ROTL( *pnWord, 7 ) ^ nLow ^ ( ( uint32 )nIrqNum << 24 );
}

/** Finds out what the processor has to give. Called once when the kernel starts. */
void init_random( void )
{
	uint32 anRegs[4];

	__asm__ __volatile__( "cpuid" : "=a"( anRegs[0] ), "=b"( anRegs[1] ), "=c"( anRegs[2] ), "=d"( anRegs[3] ) : "0"( 0 ) );
	if ( anRegs[0] >= 1 )
	{
		__asm__ __volatile__( "cpuid" : "=a"( anRegs[0] ), "=b"( anRegs[1] ), "=c"( anRegs[2] ), "=d"( anRegs[3] ) : "0"( 1 ) );
		g_bHasRdrand = ( anRegs[2] & ( 1 << 30 ) ) != 0;
	}
}

/** The two calls that drivers have always had. */
void seed( int32 nSeed )
{
	add_randomness( &nSeed, sizeof( nSeed ) );
}

uint32 rand( void )
{
	uint32 nValue;

	get_random_bytes( &nValue, sizeof( nValue ) );
	return ( nValue );
}
