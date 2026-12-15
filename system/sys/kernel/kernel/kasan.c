/*
 *  The Syllable kernel
 *  KASAN, the kernel address sanitizer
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

/* A Debug build (owner, 2026-12-13) compiles the kernel and its drivers
 * with GCC's -fsanitize=kernel-address: every load and store calls one of
 * the __asan_* functions here first, which looks at the shadow of the
 * memory (<kernel/kasan.h>) and reports an access that the shadow does not
 * allow. GCC itself writes the shadow of stack variables; the allocators
 * write the rest.
 *
 * The shadow of the memory that the kernel maps one to one, from 0 to the
 * memory size, is real pages from the start. The shadow of the rest of
 * kernel space, where kernel areas and drivers go, is one page of zeros,
 * mapped read-only (all valid), until something writes to it: the page
 * fault then gives that part of the shadow a page of its own.
 *
 * The shadow must be there before the first C function that has stack
 * variables runs, which is before the kernel has its page tables:
 * kasan_early_init(), the first thing the kernel does, turns paging on with
 * page tables that map every address to itself, except the shadow of the
 * boot stack, which is a page here. The kernel's own page tables keep that
 * page, with what the first functions wrote in it.
 *
 * This file is not checked itself (CMakeLists.txt), and nothing here may
 * call checked code on the way of a check that passes. */

#include <kernel/kasan.h>
#include <kernel/types.h>
#include <kernel/spinlock.h>
#include <kernel/tlb.h>
#include <kernel/kdebug.h>
#include <kernel/string.h>
#include <kernel/stdlib.h>
#include <kernel/smp.h>
#include <kernel/malloc.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/sysbase.h>
#include <inc/areas.h>
#include <inc/mman.h>
#include <inc/intel.h>

#define PDE_4MB		0x080	/* a page directory entry that maps 4 MB itself */

extern uint32 g_anKernelStack[];	/* the boot stack, intel.s */
extern uint32 g_anKernelStackEnd[];


/* The page tables of kasan_early_init(), and the shadow of the boot stack,
 * which is at most 32 KB: its 4 KB of shadow can touch two pages. */
static uint32 g_anEarlyPageDir[1024] __attribute__(( aligned( PAGE_SIZE ) ));
static uint32 g_anEarlyShadowTable[1024] __attribute__(( aligned( PAGE_SIZE ) ));
static uint8 g_anBootStackShadow[2 * PAGE_SIZE] __attribute__(( aligned( PAGE_SIZE ) ));

static bool g_bReady = false;		/* the shadow describes the memory */
static uint32 g_nZeroPage = 0;		/* the shadow of what has none of its own */
static uintptr_t g_nMemEnd = 0;		/* the end of the one-to-one mapping */
SPIN_LOCK( g_sShadowLock, "kasan_shadow" );

/* The places that have been reported, each once. That also ends a circle
 * of reports from a bug in what a report calls. */
#define MAX_REPORTS	256
static struct
{
	uintptr_t nIP;
	uintptr_t nCaller;
} g_asReported[MAX_REPORTS];
static int g_nReportCount = 0;
SPIN_LOCK( g_sReportLock, "kasan_report" );

/* The global variables that GCC has registered, for the reports. The
 * descriptions are GCC's, in the image of the kernel or of a driver. */
struct kasan_global
{
	const void *beg;
	size_t size;
	size_t size_with_redzone;
	const char *name;
	const char *module_name;
	uintptr_t has_dynamic_init;
	void *location;
	const char *odr_indicator;
};

#define MAX_GLOBAL_SETS	2048
static struct
{
	struct kasan_global *psGlobals;
	size_t nCount;
} g_asGlobalSets[MAX_GLOBAL_SETS];
static int g_nGlobalSetCount = 0;
SPIN_LOCK( g_sGlobalsLock, "kasan_globals" );

/* The call stacks of allocations and frees, each kept once: a stack is
 * known by its address here. The memory is never given back. */
#define STACK_FRAMES	16
#define STACK_HASH	4096
typedef struct SavedStack
{
	struct SavedStack *ss_psNext;
	uint32 ss_nHash;
	uint32 ss_nCount;
	uint32 ss_anFrames[];
} SavedStack_s;
static SavedStack_s *g_apsStacks[STACK_HASH];
static uint8 *g_pStackSpace = NULL;
static size_t g_nStackSpaceLeft = 0;
SPIN_LOCK( g_sStackLock, "kasan_stacks" );

static void current_stack( uintptr_t *pnLow, uintptr_t *pnHigh );
static void print_address( int nIndex, uintptr_t nAddress );
static void init_double_fault( void );
static void describe_guard( uintptr_t nAddress, const char *pzWhat );


/** Turn paging on with page tables that map every address to itself
 * \par Description:
 * The first thing the kernel does, before any function with stack
 * variables, whose shadow GCC writes. 4 MB pages map all 4 GB to
 * themselves, as without paging, except the shadow of the boot stack.
 *****************************************************************************/
void __no_kasan kasan_early_init( void )
{
	uintptr_t nShadow = ( uintptr_t )kasan_shadow( g_anKernelStack ) & PAGE_MASK;
	uint32 nTmp;
	int i;

	for ( i = 0; i < 1024; ++i )
	{
		g_anEarlyPageDir[i] = ( ( uint32 )i << PGDIR_SHIFT ) | PDE_4MB | PTE_PRESENT | PTE_WRITE;
	}
	for ( i = 0; i < 1024; ++i )
	{
		g_anEarlyShadowTable[i] = ( ( KASAN_SHADOW_START & PGDIR_MASK ) + i * PAGE_SIZE ) | PTE_PRESENT | PTE_WRITE;
	}
	for ( i = 0; i < 2; ++i )
	{
		g_anEarlyShadowTable[( ( nShadow >> PAGE_SHIFT ) + i ) & 1023] = ( ( uint32 )g_anBootStackShadow + i * PAGE_SIZE ) | PTE_PRESENT | PTE_WRITE;
	}
	g_anEarlyPageDir[nShadow >> PGDIR_SHIFT] = ( uint32 )g_anEarlyShadowTable | PTE_PRESENT | PTE_WRITE;

	__asm__ __volatile__( "movl %%cr4,%0; orl $0x10,%0; movl %0,%%cr4" : "=r" ( nTmp ) );	/* 4 MB pages */
	__asm__ __volatile__( "movl %0,%%cr3" : : "r" ( g_anEarlyPageDir ) : "memory" );
	__asm__ __volatile__( "movl %%cr0,%0; orl $0x80000000,%0; movl %0,%%cr0" : "=r" ( nTmp ) : : "memory" );
}


/** Map the shadow in the kernel's page tables
 * \par Description:
 * Called when the kernel's page tables are made, before they are used. The
 * shadow of the memory mapped one to one gets pages of its own, the shadow
 * of the boot stack keeps its page, and the rest is the page of zeros.
 *****************************************************************************/
void kasan_init( void )
{
	pgd_t *pDir = g_psKernelSeg->mc_pPageDir;
	uintptr_t nBootShadow = ( uintptr_t )kasan_shadow( g_anKernelStack ) & PAGE_MASK;
	uint32 *pnTable = NULL;
	uintptr_t nAddress;
	int nPages = 0;

	g_nMemEnd = g_sSysBase.ex_nTotalPageCount * PAGE_SIZE;
	g_nZeroPage = get_free_page( MEMF_CLEAR );

	for ( nAddress = KASAN_SHADOW_START; nAddress < KASAN_SHADOW_END; nAddress += PAGE_SIZE )
	{
		uintptr_t nDescribed = ( nAddress - KASAN_SHADOW_OFFSET ) << 3;
		uint32 nPage;

		if ( ( nAddress & ~PGDIR_MASK ) == 0 )
		{
			pnTable = ( uint32 * )get_free_page( MEMF_CLEAR );
			if ( pnTable == NULL )
			{
				break;
			}
			PGD_VALUE( pDir[nAddress >> PGDIR_SHIFT] ) = MK_PGDIR( ( uint32 )pnTable );
		}
		if ( nAddress >= nBootShadow && nAddress < nBootShadow + 2 * PAGE_SIZE )
		{
			nPage = ( uint32 )g_anBootStackShadow + ( nAddress - nBootShadow );
		}
		else if ( nDescribed < g_nMemEnd )
		{
			nPage = get_free_page( MEMF_CLEAR );
			if ( nPage == 0 )
			{
				break;
			}
			nPages++;
		}
		else
		{
			pnTable[( nAddress >> PAGE_SHIFT ) & 1023] = g_nZeroPage | PTE_PRESENT;
			continue;
		}
		pnTable[( nAddress >> PAGE_SHIFT ) & 1023] = nPage | PTE_PRESENT | PTE_WRITE;
	}
	if ( nAddress < KASAN_SHADOW_END || g_nZeroPage == 0 )
	{
		printk( "PANIC: KASAN: no memory for the shadow (%d pages)\n", nPages );
		for ( ;; )
			__asm__ __volatile__( "cli; hlt" );
	}
	printk( "KASAN: the shadow of the memory takes %d KB\n", nPages * ( int )( PAGE_SIZE / 1024 ) );
}


/** Start checking
 * \par Description:
 * Called when the kernel's page tables are in use, before the first
 * kmalloc(). The checks pass everything before.
 *****************************************************************************/
void kasan_init_late( void )
{
	extern void ( *__init_array_start[] )( void );
	extern void ( *__init_array_end[] )( void );
	void ( **ppfConstructor )( void );

	g_bReady = true;
	kasan_poison_free_pages();
	init_double_fault();

	/* GCC's constructors register the global variables of each source file
	 * of the kernel (kasan.lnk). */
	for ( ppfConstructor = __init_array_start; ppfConstructor < __init_array_end; ++ppfConstructor )
	{
		( *ppfConstructor )();
	}
}

bool kasan_is_ready( void )
{
	return ( g_bReady );
}


static inline pte_t *shadow_pte( uintptr_t nAddress )
{
	return ( PGD_TABLE( g_psKernelSeg->mc_pPageDir[nAddress >> PGDIR_SHIFT] ) + ( ( nAddress >> PAGE_SHIFT ) & 1023 ) );
}


/** Give a part of the shadow a page of its own
 * \par Description:
 * Called by the page fault handler first, for a write fault in the kernel.
 * A write to the page of zeros gets the shadow page there a page of its own;
 * a write on another processor may have given it one already, which this
 * processor's TLB does not know yet.
 * \return true if the fault was a write to the shadow and is handled
 *****************************************************************************/
bool kasan_handle_shadow_fault( uintptr_t nAddress, bool bWrite )
{
	pte_t *pPte;
	uint32 nFlags;

	if ( nAddress < KASAN_SHADOW_START || nAddress >= KASAN_SHADOW_END || bWrite == false || g_nZeroPage == 0 )
	{
		return ( false );
	}
	nFlags = spinlock_disable( &g_sShadowLock );
	pPte = shadow_pte( nAddress );
	if ( PTE_PAGE( *pPte ) == g_nZeroPage )
	{
		uint32 nPage = get_free_page( MEMF_CLEAR );

		if ( nPage == 0 )
		{
			spinunlock_enable( &g_sShadowLock, nFlags );
			panic( "KASAN: no memory for the shadow of %08x\n", ( unsigned int )( ( nAddress - KASAN_SHADOW_OFFSET ) << 3 ) );
			return ( false );
		}
		PTE_VALUE( *pPte ) = nPage | PTE_PRESENT | PTE_WRITE;
	}
	spinunlock_enable( &g_sShadowLock, nFlags );
	flush_tlb_page( nAddress & PAGE_MASK );
	return ( true );
}


/** Mark memory as not to be used
 * \param pAddress	The first byte, at a multiple of 8
 * \param nSize		How many bytes; a part of 8 at the end counts as 8
 * \param nValue	Why (KASAN_*)
 *****************************************************************************/
void kasan_poison( const void *pAddress, size_t nSize, uint8 nValue )
{
	if ( g_bReady == false || ( uintptr_t )pAddress >= KASAN_SHADOW_START )
	{
		return;
	}
	memset( kasan_shadow( pAddress ), nValue, ( nSize + KASAN_GRANULE - 1 ) / KASAN_GRANULE );
}


/** Mark memory as to be used
 * \param pAddress	The first byte, at a multiple of 8
 * \param nSize		How many bytes; the rest of the last 8 stays out
 *****************************************************************************/
void kasan_unpoison( const void *pAddress, size_t nSize )
{
	uint8 *pnShadow;

	if ( g_bReady == false || ( uintptr_t )pAddress >= KASAN_SHADOW_START )
	{
		return;
	}
	pnShadow = kasan_shadow( pAddress );
	memset( pnShadow, 0, nSize / KASAN_GRANULE );
	if ( nSize % KASAN_GRANULE )
	{
		pnShadow[nSize / KASAN_GRANULE] = nSize % KASAN_GRANULE;
	}
}


/** Forget what the shadow says about a kernel area that goes away
 * \par Description:
 * What a driver's globals or a pool wrote in the shadow of an area must not
 * be found by the next area at that address. Only parts of the shadow that
 * have pages of their own are written; the globals registered from there
 * are forgotten too.
 *****************************************************************************/
void kasan_clear( uintptr_t nStart, size_t nSize )
{
	uintptr_t nEnd = nStart + nSize;
	uintptr_t nShadow;
	uint32 nFlags;
	int i;

	if ( g_bReady == false )
	{
		return;
	}
	if ( nStart < g_nMemEnd )
	{
		nStart = g_nMemEnd;
	}
	if ( nEnd > KASAN_SHADOW_START || nEnd < nStart )
	{
		nEnd = KASAN_SHADOW_START;
	}
	if ( nStart >= nEnd )
	{
		return;
	}
	for ( nShadow = ( uintptr_t )kasan_shadow( ( void * )nStart ); nShadow < ( uintptr_t )kasan_shadow( ( void * )nEnd ); nShadow = ( nShadow + PAGE_SIZE ) & PAGE_MASK )
	{
		uintptr_t nPageEnd = min( ( nShadow + PAGE_SIZE ) & PAGE_MASK, ( uintptr_t )kasan_shadow( ( void * )nEnd ) );

		if ( PTE_PAGE( *shadow_pte( nShadow ) ) != g_nZeroPage )
		{
			memset( ( void * )nShadow, 0, nPageEnd - nShadow );
		}
	}

	nFlags = spinlock_disable( &g_sGlobalsLock );
	for ( i = 0; i < g_nGlobalSetCount; )
	{
		uintptr_t nSet = ( uintptr_t )g_asGlobalSets[i].psGlobals;

		if ( nSet >= nStart && nSet < nEnd )
		{
			g_asGlobalSets[i] = g_asGlobalSets[--g_nGlobalSetCount];
		}
		else
		{
			i++;
		}
	}
	spinunlock_enable( &g_sGlobalsLock, nFlags );
}


/* Marks the 8 bytes wholly inside nStart to nEnd: a neighbour may share
 * the others. */
static void poison_granules( uintptr_t nStart, uintptr_t nEnd, uint8 nValue )
{
	nStart = ( nStart + KASAN_GRANULE - 1 ) & ~( KASAN_GRANULE - 1 );
	nEnd &= ~( KASAN_GRANULE - 1 );
	if ( nStart < nEnd )
	{
		memset( kasan_shadow( ( void * )nStart ), nValue, ( nEnd - nStart ) / KASAN_GRANULE );
	}
}


/** Mark a free object of a pool as not to be used
 * \par Description:
 * For the kernel's own pools of objects, which kfree() does not see: a use
 * of an object while it is free is reported. Only the 8 bytes wholly inside
 * the object are marked, as objects need not start at a multiple of 8.
 * \param pObject	The object
 * \param nSize		Its size
 * \param nKeep		The offset of a part that the pool uses while the object
 *			is free, its links, or nSize for none
 * \param nKeepSize	The size of that part
 *****************************************************************************/
void kasan_poison_pool_object( const void *pObject, size_t nSize, size_t nKeep, size_t nKeepSize )
{
	uintptr_t nStart = ( uintptr_t )pObject;

	if ( g_bReady == false || nStart >= KASAN_SHADOW_START )
	{
		return;
	}
	poison_granules( nStart, nStart + nKeep, KASAN_POOL_FREE );
	poison_granules( nStart + nKeep + nKeepSize, nStart + nSize, KASAN_POOL_FREE );
}


/** Mark an object that a pool gives out as to be used
 * \param pObject	The object
 * \param nSize		Its size
 *****************************************************************************/
void kasan_unpoison_pool_object( const void *pObject, size_t nSize )
{
	if ( g_bReady == false || ( uintptr_t )pObject >= KASAN_SHADOW_START )
	{
		return;
	}
	poison_granules( ( uintptr_t )pObject, ( uintptr_t )pObject + nSize, 0 );
}


/* The first byte of nAddress to nAddress + nSize that may not be used, or 0. */
static uintptr_t first_bad_byte( uintptr_t nAddress, size_t nSize )
{
	uintptr_t nEnd = nAddress + nSize;

	while ( nAddress < nEnd )
	{
		int8 nShadow = *( int8 * )kasan_shadow( ( void * )nAddress );

		if ( nShadow == 0 )
		{
			nAddress = ( nAddress | ( KASAN_GRANULE - 1 ) ) + 1;
		}
		else if ( nShadow < 0 || ( int )( nAddress % KASAN_GRANULE ) >= nShadow )
		{
			return ( nAddress );
		}
		else
		{
			nAddress++;
		}
	}
	return ( 0 );
}


static const char *bug_name( uint8 nShadow )
{
	switch ( nShadow )
	{
	case KASAN_PAGE_FREE:
		return ( "use of a free page" );
	case KASAN_KMALLOC_REDZONE:
		return ( "out of bounds of a kmalloc() block" );
	case KASAN_KMALLOC_FREE:
		return ( "use after kfree()" );
	case KASAN_POOL_FREE:
		return ( "use of a free object of a pool" );
	case KASAN_GLOBAL_REDZONE:
		return ( "out of bounds of a global variable" );
	case KASAN_STACK_GUARD:
		return ( "use of the guard page under a kernel stack" );
	case KASAN_STACK_LEFT:
	case KASAN_STACK_MID:
	case KASAN_STACK_RIGHT:
		return ( "out of bounds of a stack variable" );
	case KASAN_STACK_SCOPE:
		return ( "use of a stack variable out of its scope" );
	case KASAN_ALLOCA_LEFT:
	case KASAN_ALLOCA_RIGHT:
		return ( "out of bounds of an alloca() block" );
	default:
		return ( "use of memory that may not be used" );
	}
}


static void describe_global( uintptr_t nAddress )
{
	int i;
	size_t j;

	for ( i = 0; i < g_nGlobalSetCount; ++i )
	{
		for ( j = 0; j < g_asGlobalSets[i].nCount; ++j )
		{
			struct kasan_global *psGlobal = &g_asGlobalSets[i].psGlobals[j];
			uintptr_t nBeg = ( uintptr_t )psGlobal->beg;

			if ( nAddress >= nBeg && nAddress < nBeg + psGlobal->size_with_redzone )
			{
				printk( "It is %ld bytes after the start of the %ld-byte global %s, of %s\n", ( long )( nAddress - nBeg ), ( long )psGlobal->size, psGlobal->name, psGlobal->module_name );
				return;
			}
		}
	}
}


/* Rows of the shadow around nAddress, the byte of nAddress in brackets. */
static void print_shadow( uintptr_t nAddress )
{
	uintptr_t nRow = ( nAddress & ~( 16 * KASAN_GRANULE - 1 ) ) - 2 * 16 * KASAN_GRANULE;
	int i, j;

	printk( "The shadow, one byte for each 8 bytes:\n" );
	for ( i = 0; i < 5; ++i, nRow += 16 * KASAN_GRANULE )
	{
		char zLine[100];
		char *p = zLine;

		if ( nRow >= KASAN_SHADOW_START )
		{
			break;
		}
		for ( j = 0; j < 16; ++j )
		{
			uintptr_t nByte = nRow + j * KASAN_GRANULE;
			bool bHere = ( nAddress & ~( KASAN_GRANULE - 1 ) ) == nByte;

			p += sprintf( p, bHere ? "[%02x]" : " %02x ", *kasan_shadow( ( void * )nByte ) );
		}
		printk( "  %08lx:%s\n", ( unsigned long )nRow, zLine );
	}
}


/* The stack of the current thread, or the boot stack before there is one. */
static void current_stack( uintptr_t *pnLow, uintptr_t *pnHigh )
{
	Thread_s *psThread = get_current_thread();

	if ( psThread != NULL && psThread->tc_plKStack != NULL )
	{
		/* tc_plKStack is the stack's last long. */
		*pnHigh = ( uintptr_t )( psThread->tc_plKStack + 1 );
		*pnLow = *pnHigh - psThread->tc_lKStackSize;
	}
	else
	{
		*pnLow = ( uintptr_t )g_anKernelStack;
		*pnHigh = ( uintptr_t )( g_anKernelStackEnd + 1 );
	}
}


/** Print a call stack
 * \par Description:
 * Follows the frame pointers from pFrame up, as long as they stay in the
 * current stack. An address in a driver is printed with the driver and the
 * address in it, in any context; tools/decode-fault.sh names the function
 * for both.
 *****************************************************************************/
static void print_stack_in( uintptr_t nIP, uint32 *pFrame, uintptr_t nLow, uintptr_t nHigh )
{
	int i;

	for ( i = 0; i < 64; ++i )
	{
		print_address( i, nIP );
		if ( ( uintptr_t )pFrame < nLow || ( uintptr_t )pFrame > nHigh - 8 )
		{
			break;
		}
		nIP = pFrame[1];
		if ( pFrame[0] <= ( uint32 )pFrame )
		{
			if ( nIP != 0 )
			{
				print_address( ++i, nIP );
			}
			break;
		}
		pFrame = ( uint32 * )pFrame[0];
	}
}


static void print_stack( uintptr_t nIP, uint32 *pFrame )
{
	uintptr_t nLow, nHigh;

	current_stack( &nLow, &nHigh );
	print_stack_in( nIP, pFrame, nLow, nHigh );
}


/* For other checks (kernel/debugcheck.c): print_stack(), which takes no
   lock, so it may be used with interrupts off or in an NMI */
void kasan_print_stack( uintptr_t nIP, uint32 *pFrame )
{
	print_stack( nIP, pFrame );
}


/* The call stack of a thread that is not running, from the registers
   Schedule() saved on its kernel stack: for the kernel debugger's
   trace_threads (kernel/threads.c). Takes no lock. */
void kasan_print_thread_stack( Thread_s *psThread )
{
	SysCallRegs_s *psRegs = ( SysCallRegs_s * )psThread->tr_pESP;
	uintptr_t nHigh, nLow;

	if ( psThread->tc_plKStack == NULL || psRegs == NULL )
	{
		return;
	}
	nHigh = ( uintptr_t )( psThread->tc_plKStack + 1 );
	nLow = nHigh - psThread->tc_lKStackSize;
	if ( ( uintptr_t )psRegs < nLow || ( uintptr_t )( psRegs + 1 ) > nHigh )
	{
		return;
	}
	print_stack_in( psRegs->eip, ( uint32 * )psRegs->ebp, nLow, nHigh );
}


static void print_address( int nIndex, uintptr_t nAddress )
{
	char zDriver[64];
	uintptr_t nLinkAddress;

	if ( kasan_find_driver( nAddress, zDriver, sizeof( zDriver ), &nLinkAddress ) )
	{
		printk( "%d -> %08lx  %s+%lx\n", nIndex, ( unsigned long )nAddress, zDriver, ( unsigned long )nLinkAddress );
	}
	else
	{
		printk( "%d -> %08lx\n", nIndex, ( unsigned long )nAddress );
	}
}


/** Keep the current call stack
 * \par Description:
 * For the reports: where a block was allocated and freed. A stack that is
 * kept already is not kept again.
 * \param nSkip	How many of the innermost callers to leave out
 * \return What kasan_print_saved_stack() takes, or 0 if there was no memory
 *****************************************************************************/
uint32 kasan_save_stack( int nSkip )
{
	uint32 anFrames[STACK_FRAMES];
	uint32 *pFrame = __builtin_frame_address( 0 );
	uintptr_t nLow, nHigh;
	SavedStack_s *psStack;
	uint32 nHash = 2166136261U;
	uint32 nFlags;
	int nCount = 0;
	int i;

	current_stack( &nLow, &nHigh );
	/* The frames end in what an interrupt or a system call came from,
	 * which may be anything: nothing may wrap. */
	while ( nCount < STACK_FRAMES && ( uintptr_t )pFrame >= nLow && ( uintptr_t )pFrame <= nHigh - 8 )
	{
		if ( nSkip > 0 )
		{
			nSkip--;
		}
		else
		{
			anFrames[nCount++] = pFrame[1];
		}
		if ( pFrame[0] <= ( uint32 )pFrame )
		{
			break;
		}
		pFrame = ( uint32 * )pFrame[0];
	}
	for ( i = 0; i < nCount; ++i )
	{
		nHash = ( nHash ^ anFrames[i] ) * 16777619U;
	}

	nFlags = spinlock_disable( &g_sStackLock );
	for ( psStack = g_apsStacks[nHash % STACK_HASH]; psStack != NULL; psStack = psStack->ss_psNext )
	{
		if ( psStack->ss_nHash == nHash && psStack->ss_nCount == nCount && memcmp( psStack->ss_anFrames, anFrames, nCount * 4 ) == 0 )
		{
			break;
		}
	}
	if ( psStack == NULL )
	{
		size_t nSize = sizeof( SavedStack_s ) + nCount * 4;

		if ( g_nStackSpaceLeft < nSize )
		{
			g_pStackSpace = ( uint8 * )get_free_pages( 16, 0 );
			g_nStackSpaceLeft = ( g_pStackSpace != NULL ) ? 16 * PAGE_SIZE : 0;
		}
		if ( g_nStackSpaceLeft >= nSize )
		{
			psStack = ( SavedStack_s * )g_pStackSpace;
			g_pStackSpace += nSize;
			g_nStackSpaceLeft -= nSize;
			psStack->ss_nHash = nHash;
			psStack->ss_nCount = nCount;
			memcpy( psStack->ss_anFrames, anFrames, nCount * 4 );
			psStack->ss_psNext = g_apsStacks[nHash % STACK_HASH];
			g_apsStacks[nHash % STACK_HASH] = psStack;
		}
	}
	spinunlock_enable( &g_sStackLock, nFlags );
	return ( ( uint32 )psStack );
}


static void print_saved_stack( uint32 nStack )
{
	SavedStack_s *psStack = ( SavedStack_s * )nStack;
	uint32 i;

	if ( psStack == NULL )
	{
		printk( "  (not kept)\n" );
		return;
	}
	for ( i = 0; i < psStack->ss_nCount; ++i )
	{
		print_address( i, psStack->ss_anFrames[i] );
	}
}


/** The redzone after a kmalloc() block of nSize bytes
 * \par Description:
 * As Linux: larger blocks get larger redzones, which catch accesses further
 * past their end.
 *****************************************************************************/
size_t kasan_kmalloc_redzone( size_t nSize )
{
	return ( nSize <= 64 - 16 ? 16 :
		 nSize <= 128 - 32 ? 32 :
		 nSize <= 512 - 64 ? 64 :
		 nSize <= 4096 - 128 ? 128 :
		 nSize <= ( 1 << 14 ) - 256 ? 256 :
		 nSize <= ( 1 << 15 ) - 512 ? 512 :
		 nSize <= ( 1 << 16 ) - 1024 ? 1024 : 2048 );
}


/* The kmalloc() block whose memory, used or freed, holds nAddress, or NULL. */
static KasanBlock_s *block_of( uintptr_t nAddress )
{
	uintptr_t nGranule = nAddress & ~( KASAN_GRANULE - 1 );
	KasanBlock_s *psBlock;
	int i;

	for ( i = 0; i < ( 1 << 21 ) && nGranule >= KERNEL_LOAD_ADDR; ++i, nGranule -= KASAN_GRANULE )
	{
		uint8 nShadow = *kasan_shadow( ( void * )nGranule );

		if ( nShadow == KASAN_KMALLOC_REDZONE )
		{
			break;
		}
		if ( nShadow >= KASAN_GRANULE && nShadow != KASAN_KMALLOC_FREE )
		{
			return ( NULL );
		}
	}
	psBlock = ( KasanBlock_s * )( nGranule + KASAN_GRANULE ) - 1;
	if ( psBlock->kb_nState != KASAN_BLOCK_USED && psBlock->kb_nState != KASAN_BLOCK_FREED )
	{
		return ( NULL );
	}
	return ( psBlock );
}


/* The kmalloc() block next to the redzone at nAddress, before or after it,
 * whichever is closer. */
static KasanBlock_s *block_near( uintptr_t nAddress )
{
	uintptr_t nGranule = nAddress & ~( KASAN_GRANULE - 1 );
	KasanBlock_s *psBefore = NULL;
	KasanBlock_s *psAfter = NULL;
	uintptr_t nBefore, nAfter;
	int i;

	for ( nBefore = nGranule, i = 0; i < 4096 && *kasan_shadow( ( void * )nBefore ) == KASAN_KMALLOC_REDZONE; ++i )
	{
		nBefore -= KASAN_GRANULE;
	}
	if ( i < 4096 )
	{
		psBefore = block_of( nBefore );
	}
	for ( nAfter = nGranule, i = 0; i < 4096 && *kasan_shadow( ( void * )nAfter ) == KASAN_KMALLOC_REDZONE; ++i )
	{
		nAfter += KASAN_GRANULE;
	}
	if ( i < 4096 )
	{
		psAfter = block_of( nAfter );
	}
	if ( psBefore == NULL )
	{
		return ( psAfter );
	}
	if ( psAfter == NULL )
	{
		return ( psBefore );
	}
	return ( nAddress - ( nBefore + KASAN_GRANULE ) <= nAfter - nAddress ? psBefore : psAfter );
}


/* One printk() for each line: each one begins a line of the log. */
static void describe_block( uintptr_t nAddress, KasanBlock_s *psBlock )
{
	uintptr_t nStart = ( uintptr_t )( psBlock + 1 );
	char zWhere[64];

	if ( nAddress < nStart )
	{
		sprintf( zWhere, "%ld bytes before", ( long )( nStart - nAddress ) );
	}
	else if ( nAddress >= nStart + psBlock->kb_nSize )
	{
		sprintf( zWhere, "%ld bytes after the end of", ( long )( nAddress - ( nStart + psBlock->kb_nSize ) ) );
	}
	else
	{
		sprintf( zWhere, "%ld bytes into", ( long )( nAddress - nStart ) );
	}
	printk( "It is %s a %s %ld-byte block at %08lx, allocated by thread %d at:\n", zWhere, psBlock->kb_nState == KASAN_BLOCK_FREED ? "freed" : "used", ( long )psBlock->kb_nSize, ( unsigned long )nStart, psBlock->kb_hAllocThread );
	print_saved_stack( psBlock->kb_nAllocStack );
	if ( psBlock->kb_nState == KASAN_BLOCK_FREED )
	{
		printk( "and freed by thread %d at:\n", psBlock->kb_hFreeThread );
		print_saved_stack( psBlock->kb_nFreeStack );
	}
}


/* Each place is reported once. A place is the access and the call of the
 * function that made it, given by its frame: a string function that two
 * callers use wrongly is reported for both. */
static bool first_report_from( uintptr_t nIP, uint32 *pFrame )
{
	uintptr_t nCaller = 0;
	uintptr_t nLow, nHigh;
	bool bFirst = true;
	uint32 nFlags;
	int i;

	current_stack( &nLow, &nHigh );
	if ( ( uintptr_t )pFrame >= nLow && ( uintptr_t )pFrame <= nHigh - 8 )
	{
		nCaller = pFrame[1];
	}
	nFlags = spinlock_disable( &g_sReportLock );
	for ( i = 0; i < g_nReportCount && i < MAX_REPORTS; ++i )
	{
		if ( g_asReported[i].nIP == nIP && g_asReported[i].nCaller == nCaller )
		{
			bFirst = false;
			break;
		}
	}
	if ( bFirst )
	{
		if ( g_nReportCount < MAX_REPORTS )
		{
			g_asReported[g_nReportCount].nIP = nIP;
			g_asReported[g_nReportCount].nCaller = nCaller;
		}
		else
		{
			bFirst = false;
		}
		if ( g_nReportCount++ == MAX_REPORTS )
		{
			printk( "KASAN: no more reports, %d places have been reported\n", MAX_REPORTS );
		}
	}
	spinunlock_enable( &g_sReportLock, nFlags );
	return ( bFirst );
}


static void report( uintptr_t nAddress, size_t nSize, bool bWrite, uintptr_t nIP, uint32 *pFrame, uintptr_t nBad )
{
	bool bInterrupts = ( get_cpu_flags() & EFLG_IF ) != 0;
	Thread_s *psThread;
	uint8 nShadow;

	if ( first_report_from( nIP, pFrame ) == false )
	{
		return;
	}
	nShadow = *kasan_shadow( ( void * )nBad );
	if ( nShadow < KASAN_GRANULE )
	{
		nShadow = *kasan_shadow( ( void * )( nBad + KASAN_GRANULE ) );
	}
	psThread = get_current_thread();

	printk( "KASAN: %s at %08lx, a %s of %ld bytes at %08lx\n", bug_name( nShadow ), ( unsigned long )nBad, bWrite ? "write" : "read", ( long )nSize, ( unsigned long )nAddress );
	if ( psThread != NULL )
	{
		printk( "By thread %d (%s) on processor %d%s, from:\n", psThread->tr_hThreadID, psThread->tr_zName, get_processor_id(), bInterrupts ? "" : ", interrupts off" );
	}
	else
	{
		printk( "By the boot code, from:\n" );
	}
	print_stack( nIP, pFrame );
	if ( nShadow == KASAN_GLOBAL_REDZONE )
	{
		describe_global( nBad );
	}
	else if ( nShadow == KASAN_STACK_GUARD )
	{
		describe_guard( nBad, "It is" );
	}
	else if ( nShadow == KASAN_KMALLOC_FREE || nShadow == KASAN_KMALLOC_REDZONE )
	{
		KasanBlock_s *psBlock = nShadow == KASAN_KMALLOC_FREE ? block_of( nBad ) : block_near( nBad );

		if ( psBlock != NULL )
		{
			describe_block( nBad, psBlock );
		}
	}
	print_shadow( nBad );
	printk( "KASAN: end of report\n" );
}


static inline void check( uintptr_t nAddress, size_t nSize, bool bWrite, uintptr_t nIP, uint32 *pFrame )
{
	uintptr_t nBad;

	if ( g_bReady == false || nSize == 0 || nAddress >= KASAN_SHADOW_START )
	{
		return;
	}
	if ( nAddress + nSize > KASAN_SHADOW_START || nAddress + nSize < nAddress )
	{
		nSize = KASAN_SHADOW_START - nAddress;
	}
	nBad = first_bad_byte( nAddress, nSize );
	if ( nBad != 0 )
	{
		report( nAddress, nSize, bWrite, nIP, pFrame, nBad );
	}
}

#define CALLER_IP	( ( uintptr_t )__builtin_return_address( 0 ) )
#define CALLER_FRAME	( *( uint32 ** )__builtin_frame_address( 0 ) )

/** Check memory that is about to be read, as GCC would
 * \par Description:
 * For code that reads memory without GCC seeing it: the kernel's string
 * functions are written in assembly.
 *****************************************************************************/
void kasan_check_read( const void *pAddress, size_t nSize )
{
	check( ( uintptr_t )pAddress, nSize, false, CALLER_IP, CALLER_FRAME );
}

/** memcpy(), memmove() and memset() of checked code
 * \par Description:
 * GCC calls these for its own memcpy(), memmove() and memset(), which
 * <kernel/string.h> gives checked code (asan-kernel-mem-intrinsic-prefix).
 * The whole range is checked first, in the name of the caller, and the work
 * is then done as in unchecked code.
 *****************************************************************************/
void *__asan_memcpy( void *pTo, const void *pFrom, size_t nSize );
void *__asan_memcpy( void *pTo, const void *pFrom, size_t nSize )
{
	check( ( uintptr_t )pFrom, nSize, false, CALLER_IP, CALLER_FRAME );
	check( ( uintptr_t )pTo, nSize, true, CALLER_IP, CALLER_FRAME );
	return ( memcpy( pTo, pFrom, nSize ) );
}

void *__asan_memmove( void *pTo, const void *pFrom, size_t nSize );
void *__asan_memmove( void *pTo, const void *pFrom, size_t nSize )
{
	check( ( uintptr_t )pFrom, nSize, false, CALLER_IP, CALLER_FRAME );
	check( ( uintptr_t )pTo, nSize, true, CALLER_IP, CALLER_FRAME );
	return ( memmove( pTo, pFrom, nSize ) );
}

void *__asan_memset( void *pTo, int nValue, size_t nSize );
void *__asan_memset( void *pTo, int nValue, size_t nSize )
{
	check( ( uintptr_t )pTo, nSize, true, CALLER_IP, CALLER_FRAME );
	return ( memset( pTo, nValue, nSize ) );
}

void kasan_check_write( const void *pAddress, size_t nSize )
{
	check( ( uintptr_t )pAddress, nSize, true, CALLER_IP, CALLER_FRAME );
}


/* What GCC calls. */

#define DEFINE_ASAN_ACCESS( size )							\
void __asan_load##size##_noabort( uintptr_t nAddress );					\
void __asan_load##size##_noabort( uintptr_t nAddress )					\
{											\
	check( nAddress, size, false, CALLER_IP, CALLER_FRAME );			\
}											\
void __asan_store##size##_noabort( uintptr_t nAddress );				\
void __asan_store##size##_noabort( uintptr_t nAddress )					\
{											\
	check( nAddress, size, true, CALLER_IP, CALLER_FRAME );				\
}

DEFINE_ASAN_ACCESS( 1 )
DEFINE_ASAN_ACCESS( 2 )
DEFINE_ASAN_ACCESS( 4 )
DEFINE_ASAN_ACCESS( 8 )
DEFINE_ASAN_ACCESS( 16 )

void __asan_loadN_noabort( uintptr_t nAddress, size_t nSize );
void __asan_loadN_noabort( uintptr_t nAddress, size_t nSize )
{
	check( nAddress, nSize, false, CALLER_IP, CALLER_FRAME );
}

void __asan_storeN_noabort( uintptr_t nAddress, size_t nSize );
void __asan_storeN_noabort( uintptr_t nAddress, size_t nSize )
{
	check( nAddress, nSize, true, CALLER_IP, CALLER_FRAME );
}


/** Report a kfree() that kmalloc() did not give, or one given twice
 * \param pAddress	What kfree() was given
 * \param psBlock	KASAN's record of the block, if pAddress is the start of
 *			one, used or freed; or NULL
 *****************************************************************************/
void kasan_report_bad_free( const void *pAddress, KasanBlock_s *psBlock )
{
	bool bInterrupts = ( get_cpu_flags() & EFLG_IF ) != 0;
	uint32 *pFrame = CALLER_FRAME;	/* kfree()'s */
	uintptr_t nIP = pFrame[1];	/* in its caller, the place to report */
	Thread_s *psThread;

	if ( first_report_from( nIP, ( uint32 * )pFrame[0] ) == false )
	{
		return;
	}
	psThread = get_current_thread();
	if ( psBlock != NULL && psBlock->kb_nState == KASAN_BLOCK_FREED )
	{
		printk( "KASAN: kfree() of a block that is freed already, at %08lx\n", ( unsigned long )pAddress );
	}
	else
	{
		printk( "KASAN: kfree() of memory that kmalloc() did not give, at %08lx\n", ( unsigned long )pAddress );
	}
	if ( psThread != NULL )
	{
		printk( "By thread %d (%s) on processor %d%s, from:\n", psThread->tr_hThreadID, psThread->tr_zName, get_processor_id(), bInterrupts ? "" : ", interrupts off" );
	}
	else
	{
		printk( "By the boot code, from:\n" );
	}
	print_stack( nIP, ( uint32 * )pFrame[0] );
	if ( psBlock == NULL )
	{
		uint8 nShadow = *kasan_shadow( pAddress );

		psBlock = ( nShadow == KASAN_KMALLOC_REDZONE ) ? block_near( ( uintptr_t )pAddress ) : block_of( ( uintptr_t )pAddress );
	}
	if ( psBlock != NULL )
	{
		describe_block( ( uintptr_t )pAddress, psBlock );
	}
	print_shadow( ( uintptr_t )pAddress );
	printk( "KASAN: end of report\n" );
}


/** Mark the pages on the free list as free
 * \par Description:
 * When the checks start; from then on the page allocator marks each page it
 * gives and takes back.
 *****************************************************************************/
void kasan_poison_free_pages( void )
{
	extern SpinLock_s g_sPageListSpinLock;
	Page_s *psPage;
	uint32 nFlags;

	nFlags = spinlock_disable( &g_sPageListSpinLock );
	for ( psPage = g_psFirstFreePage; psPage != NULL; psPage = psPage->p_psNext )
	{
		kasan_poison( ( void * )( psPage->p_nPageNum * PAGE_SIZE ), PAGE_SIZE, KASAN_PAGE_FREE );
	}
	spinunlock_enable( &g_sPageListSpinLock, nFlags );
}


/** Forget the stack variables below an address of the current stack
 * \par Description:
 * For code that leaves frames without their epilogues, which would have
 * cleared the shadow of their variables: a jump up the stack. Nothing is
 * done for an address outside the current stack.
 *****************************************************************************/
void kasan_unpoison_stack_below( const void *pTop )
{
	uintptr_t nTop = ( uintptr_t )pTop & ~( KASAN_GRANULE - 1 );
	uintptr_t nLow, nHigh;

	if ( g_bReady == false )
	{
		return;
	}
	current_stack( &nLow, &nHigh );
	if ( nTop > nLow && nTop <= nHigh )
	{
		kasan_unpoison( ( void * )nLow, nTop - nLow );
	}
}

/** Forget the stack variables above an address of the current stack
 * \par Description:
 * For a thread that goes to user mode from a system call that a kernel
 * function made: that function's frame, above the registers of the call,
 * is left.
 *****************************************************************************/
void kasan_unpoison_stack_above( const void *pBottom )
{
	uintptr_t nBottom = ( uintptr_t )pBottom & ~( KASAN_GRANULE - 1 );
	uintptr_t nLow, nHigh;

	if ( g_bReady == false )
	{
		return;
	}
	current_stack( &nLow, &nHigh );
	if ( nBottom >= nLow && nBottom < nHigh )
	{
		kasan_unpoison( ( void * )nBottom, nHigh - nBottom );
	}
}

/** Called before a function that does not return
 * \par Description:
 * The frames below it are left as they are, such as by a thread that exits.
 *****************************************************************************/
void __asan_handle_no_return( void );
void __asan_handle_no_return( void )
{
	kasan_unpoison_stack_below( __builtin_frame_address( 0 ) );
}


#define ALLOCA_REDZONE	32

void __asan_alloca_poison( uintptr_t nAddress, size_t nSize );
void __asan_alloca_poison( uintptr_t nAddress, size_t nSize )
{
	size_t nRoundedUp = ( nSize + KASAN_GRANULE - 1 ) & ~( KASAN_GRANULE - 1 );
	size_t nPadding = ( ( nSize + ALLOCA_REDZONE - 1 ) & ~( ALLOCA_REDZONE - 1 ) ) - nRoundedUp;

	kasan_unpoison( ( void * )nAddress, nSize );
	kasan_poison( ( void * )( nAddress - ALLOCA_REDZONE ), ALLOCA_REDZONE, KASAN_ALLOCA_LEFT );
	kasan_poison( ( void * )( nAddress + nRoundedUp ), nPadding + ALLOCA_REDZONE, KASAN_ALLOCA_RIGHT );
}

void __asan_allocas_unpoison( uintptr_t nTop, uintptr_t nBottom );
void __asan_allocas_unpoison( uintptr_t nTop, uintptr_t nBottom )
{
	uintptr_t nStart = nTop & ~( KASAN_GRANULE - 1 );
	uintptr_t nEnd = ( nBottom + KASAN_GRANULE - 1 ) & ~( KASAN_GRANULE - 1 );

	if ( nTop == 0 || nTop > nBottom )
	{
		return;
	}
	/* Whole granules: the frame above may end in the middle of the last,
	 * and a part of it left as not to be used is not. */
	kasan_unpoison( ( void * )nStart, nEnd - nStart );
}


/* A large stack variable that goes out of its scope and comes back. */
void __asan_poison_stack_memory( uintptr_t nAddress, size_t nSize );
void __asan_poison_stack_memory( uintptr_t nAddress, size_t nSize )
{
	kasan_poison( ( void * )nAddress, nSize, KASAN_STACK_SCOPE );
}

void __asan_unpoison_stack_memory( uintptr_t nAddress, size_t nSize );
void __asan_unpoison_stack_memory( uintptr_t nAddress, size_t nSize )
{
	kasan_unpoison( ( void * )nAddress, nSize );
}


/* No byte is 0, so that a string written past its array always changes
 * it. */
uintptr_t __stack_chk_guard = 0x5a3cc3a5;

/** Report a function whose stack frame was overwritten
 * \par Description:
 * GCC calls this when the word it put under a function's return address
 * has changed as the function returns (the stack protector): a stack
 * variable was written past. The function cannot return safely, so the
 * thread stops in panic().
 *****************************************************************************/
void __attribute__(( noreturn, no_stack_protector )) __stack_chk_fail( void )
{
	printk( "Stack protector: a stack frame was overwritten in the function at:\n" );
	print_stack( CALLER_IP, CALLER_FRAME );
	panic( "Stack protector: a stack frame was overwritten\n" );
	for ( ;; )
		;
}


/** Make a page of the kernel's memory a guard page, or a page again
 * \par Description:
 * A guard page is left out of the page tables that every memory context
 * shares for the kernel, so that any use of it faults.
 *****************************************************************************/
/* The page table entry of a guard page is 0, not just not present: the page
 * fault handler takes a not-present entry with a page in it for a page that
 * another thread is loading, and tries again for ever. With 0, it reports
 * the fault. The kernel maps its memory one to one, so the entry that goes
 * back is known. Its shadow says what it is, for KASAN's report. */
static void set_guard_page( uintptr_t nPage, bool bGuard )
{
	pte_t *pPte = pte_offset( pgd_offset( g_psKernelSeg, nPage ), nPage );

	if ( bGuard )
	{
		kasan_poison( ( void * )nPage, PAGE_SIZE, KASAN_STACK_GUARD );
		PTE_VALUE( *pPte ) = 0;
		flush_tlb_global();	/* no CPU may still have the page */
	}
	else
	{
		PTE_VALUE( *pPte ) = nPage | PTE_PRESENT | PTE_WRITE;	/* no CPU keeps a page that is not present */
		kasan_unpoison( ( void * )nPage, PAGE_SIZE );
	}
}

/* Say whose stack the guard page that holds nAddress is under. */
static void describe_guard( uintptr_t nAddress, const char *pzWhat )
{
	Thread_s *psThread = get_current_thread();
	uintptr_t nStack = ( nAddress & PAGE_MASK ) + PAGE_SIZE;

	if ( psThread != NULL && psThread->tc_plKStack != NULL && ( uintptr_t )( psThread->tc_plKStack + 1 ) - psThread->tc_lKStackSize == nStack )
	{
		printk( "%s in the guard page under this thread's kernel stack, which starts at %08lx\n", pzWhat, ( unsigned long )nStack );
	}
	else
	{
		printk( "%s in the guard page under the kernel stack that starts at %08lx\n", pzWhat, ( unsigned long )nStack );
	}
}

/** Say what a faulting kernel address is, if KASAN knows
 * \par Description:
 * For the page fault handler's report: a guard page under a kernel stack
 * is named, with whose stack it is.
 *****************************************************************************/
void kasan_describe_fault( uintptr_t nAddress )
{
	if ( g_bReady && nAddress < KASAN_SHADOW_START && *kasan_shadow( ( void * )nAddress ) == KASAN_STACK_GUARD )
	{
		describe_guard( nAddress, "The fault is" );
	}
}

/** Allocate a kernel stack with a guard page under it
 * \par Description:
 * A thread that runs off the end of its stack faults on the guard page at
 * once, instead of overwriting what is under its stack, and the double
 * fault handler reports it. The stack is a kmalloc() block, so that a
 * freed one waits in the quarantine: a use of a dead thread's stack is
 * reported.
 * \param nSize	The size of the stack, a multiple of PAGE_SIZE
 * \param ppBlock	Gets what kasan_free_stack() takes
 * \return The lowest address of the stack, or NULL if there is no memory
 *****************************************************************************/
void *kasan_alloc_stack( size_t nSize, void **ppBlock )
{
	uint8 *pBlock = kmalloc( nSize + 2 * PAGE_SIZE, MEMF_KERNEL | MEMF_OKTOFAIL );
	uintptr_t nGuard;

	if ( pBlock == NULL )
	{
		return ( NULL );
	}
	nGuard = ( ( uintptr_t )pBlock + PAGE_SIZE - 1 ) & PAGE_MASK;
	set_guard_page( nGuard, true );
	*ppBlock = pBlock;
	return ( ( void * )( nGuard + PAGE_SIZE ) );
}

/** Free a stack of kasan_alloc_stack() */
void kasan_free_stack( void *pBlock )
{
	set_guard_page( ( ( uintptr_t )pBlock + PAGE_SIZE - 1 ) & PAGE_MASK, false );
	kfree( pBlock );
}


/* The double fault handler runs in a task of its own, with its own stack:
 * after a kernel stack overflow, the processor cannot push the page fault
 * on the stack, which is a double fault, and there is no stack to handle
 * that on either. Each processor has its own, so that two can report at
 * once. */
static TaskStateSeg_s g_asDoubleFaultTSS[MAX_CPU_COUNT] __attribute__(( aligned( 128 ) ));
static uint32 g_aanDoubleFaultStack[MAX_CPU_COUNT][4096] __attribute__(( aligned( 16 ) ));

/** Report a double fault, a kernel stack overflow above all
 * \par Description:
 * The task of the double fault gate. The processor saved the registers of
 * what faulted in the TSS of its CPU. The thread cannot go on, so the CPU
 * stops here.
 *****************************************************************************/
static void __attribute__(( noreturn )) double_fault( void )
{
	TaskStateSeg_s *psTask = &g_asDoubleFaultTSS[get_processor_id()];
	int nCPU = ( psTask->previous >> 3 ) - 8;
	Thread_s *psThread = get_current_thread();
	TaskStateSeg_s *psOld;
	uintptr_t nFault;

	__asm__ __volatile__( "movl %%cr2,%0" : "=r" ( nFault ) );
	dbcon_panic();
	if ( nCPU < 0 || nCPU >= MAX_CPU_COUNT )
	{
		printk( "Double fault from the task %04x\n", psTask->previous );
	}
	else
	{
		psOld = &g_asProcessorDescs[nCPU].pi_sTSS;
		if ( psThread != NULL && psThread->tc_plKStack != NULL )
		{
			uintptr_t nHigh = ( uintptr_t )( psThread->tc_plKStack + 1 );
			uintptr_t nLow = nHigh - psThread->tc_lKStackSize;
			uintptr_t nESP = ( uintptr_t )psOld->esp;

			if ( ( nFault >= nLow - PAGE_SIZE && nFault < nLow ) || ( nESP >= nLow - PAGE_SIZE && nESP < nLow ) )
			{
				printk( "Kernel stack overflow: the thread ran off its stack (%08lx-%08lx) into the guard page under it\n", ( unsigned long )nLow, ( unsigned long )nHigh );
			}
		}
		printk( "Double fault: eip %08lx, esp %08lx, ebp %08lx, last page fault at %08lx\n", ( unsigned long )psOld->eip, ( unsigned long )psOld->esp, ( unsigned long )psOld->ebp, ( unsigned long )nFault );
		print_stack( ( uintptr_t )psOld->eip, ( uint32 * )psOld->ebp );
	}
	printk( "kernel panic : Double fault\n" );
	for ( ;; )
	{
		__asm__ __volatile__( "cli; hlt" );
	}
}

/* Point the double fault at a task gate, whose TSS has the last entry of
 * each processor's GDT (inc/smp.h), a TSS of the processor's own. */
static void init_double_fault( void )
{
	uint16 nSelector = KASAN_DOUBLE_FAULT_GDT << 3;
	int i;

	for ( i = 0; i < MAX_CPU_COUNT; i++ )
	{
		TaskStateSeg_s *psTSS = &g_asDoubleFaultTSS[i];

		memset( psTSS, 0, sizeof( *psTSS ) );
		psTSS->cr3 = ( uint32 * )g_psKernelSeg->mc_pPageDir;
		psTSS->eip = ( void * )double_fault;
		psTSS->eflags = 0x2;	/* interrupts off */
		psTSS->esp = &g_aanDoubleFaultStack[i][4096];
		psTSS->cs = CS_KERNEL;
		psTSS->ss = DS_KERNEL;
		psTSS->ds = DS_KERNEL;
		psTSS->es = DS_KERNEL;
		psTSS->fs = FS_PROCESSOR;
		psTSS->gs = DS_KERNEL;
		psTSS->IOMapBase = 104;	/* past the limit: no I/O map */
		set_cpu_gdt_desc_base( i, nSelector, ( uint32 )psTSS );
	}
	set_gdt_desc_limit( nSelector, 103 );
	set_gdt_desc_access( nSelector, 0x89 );	/* present, a 32-bit TSS that is not busy */

	g_sSysBase.ex_IDT[8].igt_sel = nSelector;
	g_sSysBase.ex_IDT[8].igt_offl = 0;
	g_sSysBase.ex_IDT[8].igt_offh = 0;
	g_sSysBase.ex_IDT[8].igt_ctrl = 0x8500;	/* present, a task gate */
}


/** Poison the redzones after the global variables of a source file
 * \par Description:
 * GCC calls this from a constructor of each source file, which the kernel
 * runs after kasan_init_late() and the driver loader after relocating a
 * driver.
 *****************************************************************************/
void __asan_register_globals( struct kasan_global *psGlobals, size_t nCount );
void __asan_register_globals( struct kasan_global *psGlobals, size_t nCount )
{
	uint32 nFlags;
	size_t i;

	for ( i = 0; i < nCount; ++i )
	{
		size_t nRoundedUp = ( psGlobals[i].size + KASAN_GRANULE - 1 ) & ~( KASAN_GRANULE - 1 );

		kasan_unpoison( psGlobals[i].beg, psGlobals[i].size );
		kasan_poison( ( uint8 * )psGlobals[i].beg + nRoundedUp, psGlobals[i].size_with_redzone - nRoundedUp, KASAN_GLOBAL_REDZONE );
	}
	nFlags = spinlock_disable( &g_sGlobalsLock );
	if ( g_nGlobalSetCount < MAX_GLOBAL_SETS )
	{
		g_asGlobalSets[g_nGlobalSetCount].psGlobals = psGlobals;
		g_asGlobalSets[g_nGlobalSetCount].nCount = nCount;
		g_nGlobalSetCount++;
	}
	spinunlock_enable( &g_sGlobalsLock, nFlags );
}

void __asan_unregister_globals( struct kasan_global *psGlobals, size_t nCount );
void __asan_unregister_globals( struct kasan_global *psGlobals, size_t nCount )
{
	uint32 nFlags;
	int i;

	nFlags = spinlock_disable( &g_sGlobalsLock );
	for ( i = 0; i < g_nGlobalSetCount; ++i )
	{
		if ( g_asGlobalSets[i].psGlobals == psGlobals )
		{
			g_asGlobalSets[i] = g_asGlobalSets[--g_nGlobalSetCount];
			break;
		}
	}
	spinunlock_enable( &g_sGlobalsLock, nFlags );
}
