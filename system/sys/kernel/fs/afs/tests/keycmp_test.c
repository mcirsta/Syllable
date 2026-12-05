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

	for( ;; )
	{
		linux_syscall( 1, 0, 0, 0 );
	}
}
