/* Behaviour test for keycmp.c, built with the kernel's compiler settings and
 * run as a static 32-bit Linux program (see ../../../kernel/tests/lib_test.c).
 */
#include <kernel/types.h>
#include <kernel/string.h>

#include "../afs.h"
#include "../btree.h"

static int linux_syscall( int nCall, int nArg1, int nArg2, int nArg3 )
{
	int nRet;

	__asm__ volatile ( "int $0x80":"=a" ( nRet ):"a"( nCall ), "b"( nArg1 ), "c"( nArg2 ), "d"( nArg3 ):"memory" );
	return( nRet );
}

static void fail( const char *pzText )
{
	int nLen = 0;

	while( pzText[nLen] != 0 )
	{
		nLen++;
	}
	linux_syscall( 4, 2, ( int )pzText, nLen );
	for( ;; )
	{
		linux_syscall( 1, 1, 0, 0 );
	}
}

/* Strictly ascending, so the expected result for two entries is the order
 * of their positions. The compiler stores these constants; no code here
 * does floating-point arithmetic. */
static const float g_avFloats[] = {
	-__builtin_inff(), -3.0e38f, -65536.5f, -1.5f, -1.0f, -1.0e-30f, -1.0e-42f /* subnormal */,
	0.0f, 1.0e-42f, 1.0e-30f, 1.0f, 1.5f, 65536.5f, 3.0e38f, __builtin_inff(), __builtin_nanf( "" )
};

static const double g_avDoubles[] = {
	-__builtin_inf(), -1.0e308, -4294967296.5, -1.5, -1.0, -1.0e-300, -1.0e-320 /* subnormal */,
	0.0, 1.0e-320, 1.0e-300, 1.0, 1.5, 4294967296.5, 1.0e308, __builtin_inf(), __builtin_nan( "" )
};

#define COUNT( a ) ( ( int )( sizeof( a ) / sizeof( ( a )[0] ) ) )

void _start( void )
{
	static const float vFloatZero = 0.0f, vFloatNegZero = -0.0f;
	static const double vDoubleZero = 0.0, vDoubleNegZero = -0.0;
	uint8 anBuffer[16];
	int i;
	int j;

	for( i = 0; i < COUNT( g_avFloats ); ++i )
	{
		for( j = 0; j < COUNT( g_avFloats ); ++j )
		{
			int nExpected = ( i == j ) ? 0 : ( i < j ) ? -1 : 1;

			if( bt_cmp_float_keys( &g_avFloats[i], &g_avFloats[j] ) != nExpected )
			{
				fail( "keycmp_test: wrong order for a pair of float keys\n" );
			}
		}
	}
	for( i = 0; i < COUNT( g_avDoubles ); ++i )
	{
		for( j = 0; j < COUNT( g_avDoubles ); ++j )
		{
			int nExpected = ( i == j ) ? 0 : ( i < j ) ? -1 : 1;

			if( bt_cmp_double_keys( &g_avDoubles[i], &g_avDoubles[j] ) != nExpected )
			{
				fail( "keycmp_test: wrong order for a pair of double keys\n" );
			}
		}
	}

	if( bt_cmp_float_keys( &vFloatZero, &vFloatNegZero ) != 0 || bt_cmp_float_keys( &vFloatNegZero, &vFloatZero ) != 0 )
	{
		fail( "keycmp_test: float 0.0 and -0.0 differ\n" );
	}
	if( bt_cmp_double_keys( &vDoubleZero, &vDoubleNegZero ) != 0 || bt_cmp_double_keys( &vDoubleNegZero, &vDoubleZero ) != 0 )
	{
		fail( "keycmp_test: double 0.0 and -0.0 differ\n" );
	}

	/* Keys inside a BTree node are not aligned. */
	memcpy( anBuffer + 1, &g_avFloats[3], 4 );
	memcpy( anBuffer + 7, &g_avFloats[10], 4 );
	if( bt_cmp_float_keys( anBuffer + 1, anBuffer + 7 ) != -1 )
	{
		fail( "keycmp_test: unaligned float keys\n" );
	}
	memcpy( anBuffer + 1, &g_avDoubles[12], 8 );
	if( bt_cmp_double_keys( anBuffer + 1, &g_avDoubles[4] ) != 1 )
	{
		fail( "keycmp_test: unaligned double keys\n" );
	}

	/* The keys of an index: a value and then the number of an inode. Each
	 * table is in ascending order.
	 */
	{
		static const struct
		{
			int32 nValue;
			int64 nInode;
		} __attribute__ ( ( packed ) ) asInt32[] = { { -0x7fffffff - 1, 5 }, { -1, 9 }, { 0, -3 }, { 0, 1 }, { 0, 2 }, { 7, 0 }, { 0x7fffffff, 1 } };
		static const struct
		{
			int64 nValue;
			int64 nInode;
		} __attribute__ ( ( packed ) ) asInt64[] = { { -0x7fffffffffffffffLL - 1, 0 }, { -5000000000LL, 3 }, { 0, 1 }, { 5000000000LL, 0 }, { 5000000000LL, 1 } };
		static const struct
		{
			double vValue;
			int64 nInode;
		} __attribute__ ( ( packed ) ) asDouble[] = { { -2.5, 7 }, { -0.5, 1 }, { 0.5, 1 }, { 0.5, 2 }, { 3.5, 0 } };
		static const struct
		{
			const char *pzValue;
			int nSize;
			int64 nInode;
		} asString[] = { { "", 0, 5 }, { "a", 1, 1 }, { "a", 1, 2 }, { "ab", 2, 0 }, { "b", 1, 0 }, { "\xc3\xa9", 2, 0 } };
		uint8 anKey1[32];
		uint8 anKey2[32];

		for( i = 0; i < COUNT( asInt32 ); ++i )
		{
			for( j = 0; j < COUNT( asInt32 ); ++j )
			{
				int nOrder = afs_cmp_index_keys( e_KeyTypeInt32, &asInt32[i], 12, &asInt32[j], 12 );

				if( ( i == j ) ? ( nOrder != 0 ) : ( i < j ) ? ( nOrder >= 0 ) : ( nOrder <= 0 ) )
				{
					fail( "keycmp_test: wrong order for a pair of int32 keys of an index\n" );
				}
			}
		}
		for( i = 0; i < COUNT( asInt64 ); ++i )
		{
			for( j = 0; j < COUNT( asInt64 ); ++j )
			{
				int nOrder = afs_cmp_index_keys( e_KeyTypeInt64, &asInt64[i], 16, &asInt64[j], 16 );

				if( ( i == j ) ? ( nOrder != 0 ) : ( i < j ) ? ( nOrder >= 0 ) : ( nOrder <= 0 ) )
				{
					fail( "keycmp_test: wrong order for a pair of int64 keys of an index\n" );
				}
			}
		}
		for( i = 0; i < COUNT( asDouble ); ++i )
		{
			for( j = 0; j < COUNT( asDouble ); ++j )
			{
				int nOrder = afs_cmp_index_keys( e_KeyTypeDouble, &asDouble[i], 16, &asDouble[j], 16 );

				if( ( i == j ) ? ( nOrder != 0 ) : ( i < j ) ? ( nOrder >= 0 ) : ( nOrder <= 0 ) )
				{
					fail( "keycmp_test: wrong order for a pair of double keys of an index\n" );
				}
			}
		}
		for( i = 0; i < COUNT( asString ); ++i )
		{
			for( j = 0; j < COUNT( asString ); ++j )
			{
				int nOrder;

				memcpy( anKey1, asString[i].pzValue, asString[i].nSize );
				memcpy( anKey1 + asString[i].nSize, &asString[i].nInode, 8 );
				memcpy( anKey2, asString[j].pzValue, asString[j].nSize );
				memcpy( anKey2 + asString[j].nSize, &asString[j].nInode, 8 );
				nOrder = afs_cmp_index_keys( e_KeyTypeIndexString, anKey1, asString[i].nSize + 8, anKey2, asString[j].nSize + 8 );
				if( ( i == j ) ? ( nOrder != 0 ) : ( i < j ) ? ( nOrder >= 0 ) : ( nOrder <= 0 ) )
				{
					fail( "keycmp_test: wrong order for a pair of string keys of an index\n" );
				}
			}
		}
	}

	for( ;; )
	{
		linux_syscall( 1, 0, 0, 0 );
	}
}
