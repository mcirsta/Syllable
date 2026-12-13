/*
 *  kasan_driver_test - bugs in a driver, which KASAN must report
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
 */

/* A boot module of kasan_test only (kernel/tests/kasan_test.cmake), which
 * checks that each bug is reported, in this order, in the function that
 * has it: a driver's code, its global variables and its string functions
 * are checked as the kernel's are. */

#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/malloc.h>
#include <kernel/string.h>
#include <macros.h>

#define TEST_FUNCTION static void __attribute__(( noinline ))

/* The compiler cannot see that these are 0 and that the result is unused. */
static volatile int g_nZero = 0;
static volatile uint8 g_nSink;

TEST_FUNCTION kasan_driver_test_kmalloc( void )
{
	uint8 *pBlock = kmalloc( 13, MEMF_KERNEL );

	g_nSink = pBlock[13 + g_nZero];
	kfree( pBlock );
}

TEST_FUNCTION kasan_driver_test_use_after_free( void )
{
	uint8 *pBlock = kmalloc( 24, MEMF_KERNEL );

	kfree( pBlock );
	g_nSink = pBlock[g_nZero];
}

static char g_acGlobal[21];

TEST_FUNCTION kasan_driver_test_global( void )
{
	volatile char *pc = g_acGlobal;

	g_nSink = pc[21 + g_nZero];
}

TEST_FUNCTION kasan_driver_test_stack( void )
{
	char acLocal[10];
	volatile char *pc = acLocal;

	pc[0] = 1;
	g_nSink = pc[10 + g_nZero];
}

TEST_FUNCTION kasan_driver_test_memcpy( void )
{
	uint8 *pBlock = kmalloc( 30, MEMF_KERNEL );
	uint8 anSource[31] = { 0 };

	memcpy( pBlock, anSource, 31 + g_nZero );
	kfree( pBlock );
}

status_t device_init( int nDeviceID )
{
	kasan_driver_test_kmalloc();
	kasan_driver_test_use_after_free();
	kasan_driver_test_global();
	kasan_driver_test_stack();
	kasan_driver_test_memcpy();
	printk( "kasan_driver_test: done\n" );
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
