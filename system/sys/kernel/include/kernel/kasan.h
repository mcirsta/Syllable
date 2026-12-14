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

#ifndef __F_KERNEL_KASAN_H__
#define __F_KERNEL_KASAN_H__

#include <kernel/types.h>

/* A Debug build checks every memory access of the kernel and its drivers
 * against a shadow of the kernel's memory (kernel/kasan.c). One shadow byte
 * describes 8 bytes: 0, all 8 may be used; 1 to 7, only the first so many;
 * a value from 0x80 up, none, and the value says why.
 *
 * The shadow of address A is at (A >> 3) + KASAN_SHADOW_OFFSET: the kernel's
 * 2 GB need 256 MB, the top of kernel space. User memory, from 2 GB up, is
 * not described. */
#define KASAN_SHADOW_START	0x70000000
#define KASAN_SHADOW_END	0x80000000	/* the first address after it */
#define KASAN_SHADOW_OFFSET	0x70000000	/* GCC's -fasan-shadow-offset */
#define KASAN_GRANULE		8

#define KASAN_PAGE_FREE		0xff	/* a page on the free list */
#define KASAN_KMALLOC_REDZONE	0xfc	/* around a kmalloc() block, and its unused blocks */
#define KASAN_KMALLOC_FREE	0xfb	/* a kfree()d block */
#define KASAN_POOL_FREE		0xfa	/* a free object of a pool (inodes, cache blocks) */
#define KASAN_GLOBAL_REDZONE	0xf9	/* after a global variable */
#define KASAN_STACK_GUARD	0xf5	/* the guard page under a kernel stack */
#define KASAN_STACK_LEFT	0xf1	/* around stack variables, written by GCC */
#define KASAN_STACK_MID		0xf2
#define KASAN_STACK_RIGHT	0xf3
#define KASAN_STACK_SCOPE	0xf8	/* a stack variable out of its scope, written by GCC */
#define KASAN_ALLOCA_LEFT	0xca	/* around an alloca() block */
#define KASAN_ALLOCA_RIGHT	0xcb

/* What KASAN keeps of a kmalloc() block, between its header and the memory
 * that kmalloc() gives, where it is also a redzone: who allocated it and
 * who freed it. */
typedef struct KasanBlock
{
	uint32 kb_nState;		/* KASAN_BLOCK_USED or KASAN_BLOCK_FREED */
	uint32 kb_nSize;		/* what was asked for */
	uint32 kb_nBlockSize;		/* the whole block, its header included */
	uint32 kb_nAllocStack;		/* call stacks, from kasan_save_stack() */
	uint32 kb_nFreeStack;
	int kb_hAllocThread;
	int kb_hFreeThread;
	struct KasanBlock *kb_psNext;	/* in the quarantine */
} KasanBlock_s;

#define KASAN_BLOCK_USED	0x4b41534d
#define KASAN_BLOCK_FREED	0x4b415346
#define KASAN_FREED_BYTE	0x6b	/* what freed memory is filled with */

#ifdef SYLLABLE_KASAN

/* Code that must not be checked: what runs before the shadow is there, and
 * what reads memory it does not own on purpose (the debugger, stack traces). */
#define __no_kasan	__attribute__(( no_sanitize_address ))

static inline uint8 *kasan_shadow( const void *pAddress )
{
	return ( ( uint8 * )( ( ( uintptr_t )pAddress >> 3 ) + KASAN_SHADOW_OFFSET ) );
}

void kasan_early_init( void );
void kasan_init( void );
void kasan_init_late( void );
bool kasan_is_ready( void );

void kasan_poison( const void *pAddress, size_t nSize, uint8 nValue );
void kasan_unpoison( const void *pAddress, size_t nSize );
void kasan_poison_pool_object( const void *pObject, size_t nSize, size_t nKeep, size_t nKeepSize );
void kasan_unpoison_pool_object( const void *pObject, size_t nSize );
void kasan_clear( uintptr_t nStart, size_t nSize );
bool kasan_handle_shadow_fault( uintptr_t nAddress, bool bWrite );

void kasan_check_read( const void *pAddress, size_t nSize );
void kasan_check_write( const void *pAddress, size_t nSize );
void kasan_unpoison_stack_below( const void *pTop );
void kasan_unpoison_stack_above( const void *pBottom );

uint32 kasan_save_stack( int nSkip );
void kasan_print_stack( uintptr_t nIP, uint32 *pFrame );
struct _Thread;
void kasan_print_thread_stack( struct _Thread *psThread );
size_t kasan_kmalloc_redzone( size_t nSize );
void kasan_report_bad_free( const void *pAddress, KasanBlock_s *psBlock );
void kasan_poison_free_pages( void );
void kasan_self_test( void );
bool kasan_find_driver( uintptr_t nAddress, char *pzName, size_t nNameSize, uintptr_t *pnLinkAddress );
void stack_protector_self_test( void );
void stack_overflow_self_test( void );
void area_gap_self_test( void );
void guard_page_self_test( void );

/* Kernel stacks with a guard page under them, and the double fault
 * handler that reports a thread that runs into one, in its own task: the
 * GDT entry of its TSS, after the TSS of each CPU. */
void *kasan_alloc_stack( size_t nSize, void **ppBlock );
void kasan_free_stack( void *pBlock );
void kasan_describe_fault( uintptr_t nAddress );
#define KASAN_DOUBLE_FAULT_GDT	( 8 + MAX_CPU_COUNT )

/* The stack protector: GCC puts this word under the return address of
 * every function and calls __stack_chk_fail() if it has changed when the
 * function returns. */
extern uintptr_t __stack_chk_guard;
void __stack_chk_fail( void ) __attribute__(( noreturn ));

/* What GCC calls from checked code, which the kernel exports to drivers
 * (ksyms.c). */
struct kasan_global;
void __asan_load1_noabort( uintptr_t nAddress );
void __asan_load2_noabort( uintptr_t nAddress );
void __asan_load4_noabort( uintptr_t nAddress );
void __asan_load8_noabort( uintptr_t nAddress );
void __asan_load16_noabort( uintptr_t nAddress );
void __asan_loadN_noabort( uintptr_t nAddress, size_t nSize );
void __asan_store1_noabort( uintptr_t nAddress );
void __asan_store2_noabort( uintptr_t nAddress );
void __asan_store4_noabort( uintptr_t nAddress );
void __asan_store8_noabort( uintptr_t nAddress );
void __asan_store16_noabort( uintptr_t nAddress );
void __asan_storeN_noabort( uintptr_t nAddress, size_t nSize );
void *__asan_memcpy( void *pTo, const void *pFrom, size_t nSize );
void *__asan_memmove( void *pTo, const void *pFrom, size_t nSize );
void *__asan_memset( void *pTo, int nValue, size_t nSize );
void __asan_register_globals( struct kasan_global *psGlobals, size_t nCount );
void __asan_unregister_globals( struct kasan_global *psGlobals, size_t nCount );
void __asan_handle_no_return( void );
void __asan_alloca_poison( uintptr_t nAddress, size_t nSize );
void __asan_allocas_unpoison( uintptr_t nTop, uintptr_t nBottom );
void __asan_poison_stack_memory( uintptr_t nAddress, size_t nSize );
void __asan_unpoison_stack_memory( uintptr_t nAddress, size_t nSize );

#else /* SYLLABLE_KASAN */

#define __no_kasan

static inline void kasan_poison( const void *pAddress, size_t nSize, uint8 nValue ) {}
static inline void kasan_unpoison( const void *pAddress, size_t nSize ) {}
static inline void kasan_poison_pool_object( const void *pObject, size_t nSize, size_t nKeep, size_t nKeepSize ) {}
static inline void kasan_unpoison_pool_object( const void *pObject, size_t nSize ) {}
static inline void kasan_clear( uintptr_t nStart, size_t nSize ) {}
static inline void kasan_check_read( const void *pAddress, size_t nSize ) {}
static inline void kasan_check_write( const void *pAddress, size_t nSize ) {}
static inline void kasan_unpoison_stack_below( const void *pTop ) {}
static inline void kasan_unpoison_stack_above( const void *pBottom ) {}

#endif /* SYLLABLE_KASAN */

#endif /* __F_KERNEL_KASAN_H__ */
