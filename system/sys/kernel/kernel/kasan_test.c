/*
 *  The Syllable kernel
 *  KASAN: one bug of each kind, to see that it is reported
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

/* With the kernel argument kasan_test=true, a Debug build makes one bug of
 * each kind that KASAN finds, early in the boot, and then boots as usual.
 * tests/kasan_test.cmake looks for the reports, in this order. Each bug is
 * in a function of its own, which the report must name: KASAN reports each
 * place once.
 */

#include <kernel/kasan.h>
#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/malloc.h>
#include <kernel/string.h>
#include <kernel/irq.h>
#include <kernel/atomic.h>
#include <kernel/bitops.h>
#include <kernel/areas.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/mman.h>
#include <inc/intel.h>

#define TEST_FUNCTION	static void __attribute__(( noinline ))

/* Not known when compiling: the bugs are made when the kernel runs. */
static volatile int g_nZero = 0;
static volatile uint8 g_nSink;

TEST_FUNCTION kasan_test_kmalloc_right( void )
{
	uint8 *pBlock = kmalloc( 13, MEMF_KERNEL );

	g_nSink = pBlock[13 + g_nZero];
	kfree( pBlock );
}

TEST_FUNCTION kasan_test_kmalloc_left( void )
{
	uint8 *pBlock = kmalloc( 16, MEMF_KERNEL );

	g_nSink = pBlock[-1 + g_nZero];
	kfree( pBlock );
}

TEST_FUNCTION kasan_test_large_right( void )
{
	uint8 *pBlock = kmalloc( 20000, MEMF_KERNEL );

	pBlock[20000 + g_nZero] = 1;
	kfree( pBlock );
}

TEST_FUNCTION kasan_test_use_after_free( void )
{
	uint8 *pBlock = kmalloc( 40, MEMF_KERNEL );

	kfree( pBlock );
	g_nSink = pBlock[8 + g_nZero];
}

TEST_FUNCTION kasan_test_large_use_after_free( void )
{
	uint8 *pBlock = kmalloc( 20000, MEMF_KERNEL );

	kfree( pBlock );
	pBlock[19999 + g_nZero] = 1;
}

TEST_FUNCTION kasan_test_double_free( void )
{
	uint8 *pBlock = kmalloc( 24, MEMF_KERNEL );

	kfree( pBlock );
	kfree( pBlock );
}

TEST_FUNCTION kasan_test_bad_free( void )
{
	uint8 *pBlock = kmalloc( 24, MEMF_KERNEL );

	kfree( pBlock + 8 );
	kfree( pBlock );
}

/* The arrays are read through a pointer: UBSan checks an index into an
 * array whose size it knows, and would stop first. */
TEST_FUNCTION kasan_test_stack( void )
{
	char acBuffer[8];
	volatile char *pc = acBuffer;

	pc[8 + g_nZero] = 0;
}

TEST_FUNCTION kasan_test_scope( void )
{
	volatile char *pc;

	{
		char c = 1;

		pc = &c;
	}
	g_nSink = *pc;
}

TEST_FUNCTION kasan_test_alloca( void )
{
	int nSize = 5 + g_nZero;
	char acBuffer[nSize];
	volatile char *pc = acBuffer;

	g_nSink = pc[nSize];
}

TEST_FUNCTION kasan_test_memcpy( void )
{
	uint8 *pBlock = kmalloc( 10, MEMF_KERNEL );
	uint8 anSource[11] = { 0 };

	memcpy( pBlock, anSource, 11 + g_nZero );
	kfree( pBlock );
}

/* Two callers of one string function that both use it wrongly: both are
 * reported. */
TEST_FUNCTION kasan_test_strcpy( void )
{
	char *pzBlock = kmalloc( 4, MEMF_KERNEL );

	strcpy( pzBlock, "four" );
	kfree( pzBlock );
}

TEST_FUNCTION kasan_test_strcpy_again( void )
{
	char *pzBlock = kmalloc( 5, MEMF_KERNEL );

	strcpy( pzBlock, "fives" );
	kfree( pzBlock );
}

static char g_acGlobal[13];

TEST_FUNCTION kasan_test_global( void )
{
	volatile char *pc = g_acGlobal;

	g_nSink = pc[13 + g_nZero];
}

/* A free object of a pool: its links may be used, the rest not. The links
 * have 8 bytes of their own here; bytes that share 8 with them stay usable. */
struct pool_object
{
	uint32 anData[2];
	void *apLinks[2];
	uint32 anMore[2];
};

TEST_FUNCTION kasan_test_pool( void )
{
	struct pool_object *psObject = kmalloc( sizeof( *psObject ), MEMF_KERNEL );
	volatile uint32 *pn = psObject->anMore;

	kasan_poison_pool_object( psObject, sizeof( *psObject ), __builtin_offsetof( struct pool_object, apLinks ), sizeof( psObject->apLinks ) );
	psObject->apLinks[g_nZero] = NULL;
	g_nSink = pn[g_nZero];
	kasan_unpoison_pool_object( psObject, sizeof( *psObject ) );
	kfree( psObject );
}

/* The atomic and bit operations are assembly, which GCC does not check:
 * they check their word themselves. */
TEST_FUNCTION kasan_test_atomic( void )
{
	atomic_t *psCount = kmalloc( sizeof( *psCount ), MEMF_KERNEL );

	kfree( psCount );
	atomic_inc( psCount );
}

TEST_FUNCTION kasan_test_bit( void )
{
	uint32 *pnBits = kmalloc( sizeof( *pnBits ), MEMF_KERNEL );

	set_bit( 32 + g_nZero, pnBits );
	kfree( pnBits );
}

TEST_FUNCTION kasan_test_free_page( void )
{
	uint32 nFlags = cli();	/* nobody may take the page again before */
	uint32 nPage = get_free_page( 0 );

	free_pages( nPage, 1 );
	g_nSink = *( volatile uint8 * )( nPage + g_nZero );
	put_cpu_flags( nFlags );
}

/* Writes past its array, unchecked by KASAN, whose redzones would take
 * the bytes: the stack protector must stop the thread here. */
static void __no_kasan __attribute__(( noinline )) stack_protector_test_overflow( void )
{
	char acBuffer[8];
	volatile char *pc = acBuffer;
	int i;

	for ( i = 0; i < 16 + g_nZero; ++i )
	{
		pc[i] = 'x';
	}
}

/* Its frames are larger than a page, which GCC touches a page at a time
 * as it makes one, so that the overflow cannot jump over the guard page. */
static int __attribute__(( noinline )) stack_overflow_test_recurse( int nDepth )
{
	volatile char acFrame[6000];

	acFrame[g_nZero] = ( char )nDepth;
	if ( nDepth > 1000000 + g_nZero )
	{
		return ( acFrame[g_nZero] );
	}
	return ( stack_overflow_test_recurse( nDepth + 1 ) + acFrame[g_nZero] );
}

/* stack_overflow_test=true (tests/panic_test.cmake): the thread runs off
 * its stack and does not come back. */
void stack_overflow_self_test( void )
{
	printk( "Stack overflow: the self-test starts\n" );
	g_nSink = stack_overflow_test_recurse( 0 );
	printk( "Stack overflow: the self-test came back\n" );
}

static void __attribute__(( noinline )) area_gap_test_read( volatile uint8 *pArea )
{
	g_nSink = pArea[PAGE_SIZE + g_nZero];
}

/* area_gap_test=true (tests/panic_test.cmake): two kernel areas made one
 * after the other, and a read past the first, which must fault on the page
 * between them. The thread does not come back. */
void area_gap_self_test( void )
{
	void *pFirst = NULL;
	void *pSecond = NULL;

	create_area( "area_gap_test_1", &pFirst, PAGE_SIZE, PAGE_SIZE, AREA_KERNEL | AREA_FULL_ACCESS, AREA_FULL_LOCK );
	create_area( "area_gap_test_2", &pSecond, PAGE_SIZE, PAGE_SIZE, AREA_KERNEL | AREA_FULL_ACCESS, AREA_FULL_LOCK );
	printk( "Area gap: the self-test starts, with areas at %p and %p\n", pFirst, pSecond );
	area_gap_test_read( pFirst );
	printk( "Area gap: the self-test came back\n" );
}

static void __attribute__(( noinline )) guard_page_test_read( volatile uint8 *pGuard )
{
	g_nSink = pGuard[g_nZero];
}

/* guard_page_test=true (tests/panic_test.cmake): a read through a pointer
 * into the guard page under the thread's stack, with room left on the
 * stack. KASAN reports it, and then the page fault, which kills the
 * thread. */
void guard_page_self_test( void )
{
	Thread_s *psThread = get_current_thread();
	uintptr_t nLow = ( uintptr_t )( psThread->tc_plKStack + 1 ) - psThread->tc_lKStackSize;

	printk( "Guard page: the self-test starts, with the stack at %08lx\n", ( unsigned long )nLow );
	guard_page_test_read( ( volatile uint8 * )( nLow - 64 ) );
	printk( "Guard page: the self-test came back\n" );
}

/* stack_protector_test=true (tests/panic_test.cmake): the thread does not
 * come back. */
void stack_protector_self_test( void )
{
	printk( "Stack protector: the self-test starts\n" );
	stack_protector_test_overflow();
	printk( "Stack protector: the self-test came back\n" );
}

void kasan_self_test( void )
{
	printk( "KASAN: the self-test starts\n" );
	kasan_test_kmalloc_right();
	kasan_test_kmalloc_left();
	kasan_test_large_right();
	kasan_test_use_after_free();
	kasan_test_large_use_after_free();
	kasan_test_double_free();
	kasan_test_bad_free();
	kasan_test_stack();
	kasan_test_scope();
	kasan_test_alloca();
	kasan_test_global();
	kasan_test_memcpy();
	kasan_test_strcpy();
	kasan_test_strcpy_again();
	kasan_test_pool();
	kasan_test_atomic();
	kasan_test_bit();
	kasan_test_free_page();
	printk( "KASAN: the self-test is done\n" );
}
