/*
 *  The Syllable kernel
 *  Intel descriptors support
 *  Copyright (C) 2003 The Syllable Team
 *  Copyright (C) 1999 - 2001 Kurt Skauen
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

#include <kernel/types.h>
#include <kernel/irq.h>
#include <kernel/spinlock.h>
#include <kernel/udelay.h>
#include <kernel/tlb.h>
#include <kernel/stdlib.h>
#include <kernel/kdebug.h>
#include <kernel/kasan.h>
#include <kernel/multiboot.h>
#include <posix/errno.h>

#include <inc/scheduler.h>
#include <inc/smp.h>
#include <inc/sysbase.h>
#include <inc/areas.h>

extern uint32 g_anKernelStackEnd[];
/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

bool set_gdt_desc_base( uint16 desc, uint32 base )
{
	int i;

	/* set_gdt_desc_base(), set_gdt_desc_limit() and set_gdt_desc_access()
	 * change the descriptor in the GDT of every processor */
	for ( i = 0; i < MAX_CPU_COUNT; i++ )
	{
		set_cpu_gdt_desc_base( i, desc, base );
	}
	return ( true );
}

/** Sets the base of a descriptor in the GDT of one processor
 * \par Description:
 * For the descriptors of which each processor has its own: that of
 * thread-local storage (GS_TLS), whose base on each processor is that of
 * the thread it runs, and the double fault's TSS. A caller that changes its
 * own processor's descriptor has interrupts off, so that it is not moved
 * to another processor before it writes.
 * \param nCPU	The processor, as get_processor_id() gives it
 * \param desc	The selector of the descriptor
 * \param base	The base address
 ****************************************************************************/
void set_cpu_gdt_desc_base( int nCPU, uint16 desc, uint32 base )
{
	struct i3Desc *psDesc = &g_asProcessorDescs[nCPU].pi_asGDT[desc >> 3];

	psDesc->desc_bsl = base & 0xffff;
	psDesc->desc_bsm = ( base >> 16 ) & 0xff;
	psDesc->desc_bsh = ( base >> 24 ) & 0xff;
}

/*****************************************************************************
 * NAME:
 * DESC: The get_gdt_desc_*() calls read the GDT of the calling processor.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

uint32 get_gdt_desc_base( uint16 desc )
{
	struct i3Desc *psDesc = &g_asProcessorDescs[get_processor_id()].pi_asGDT[desc >> 3];
	uint32 base;

	base = psDesc->desc_bsl;
	base += psDesc->desc_bsm << 16;
	base += psDesc->desc_bsh << 24;
	return ( base );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

bool set_gdt_desc_limit( uint16 desc, uint32 limit )
{
	uint8 nHigh = 0x40;	/* a 32 bit segment */
	int i;

	if ( limit > 0x000fffff )
	{
		nHigh |= 0x80;	/* 4K granularity       */
		limit >>= 12;
	}
	nHigh |= ( limit >> 16 ) & 0x0f;

	for ( i = 0; i < MAX_CPU_COUNT; i++ )
	{
		g_asProcessorDescs[i].pi_asGDT[desc >> 3].desc_lml = limit & 0xffff;
		g_asProcessorDescs[i].pi_asGDT[desc >> 3].desc_lmh = nHigh;
	}
	return ( true );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

uint32 get_gdt_desc_limit( uint16 desc )
{
	struct i3Desc *psDesc = &g_asProcessorDescs[get_processor_id()].pi_asGDT[desc >> 3];
	uint32 limit;

	limit = psDesc->desc_lml;
	limit += ( psDesc->desc_lmh & 0x0f ) << 16;

	if ( psDesc->desc_lmh & 0x80 )	/* check granularity bit        */
	{
		limit <<= 12;
	}
	return ( limit );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE: A system descriptor, such as a TSS, gets bit 22 clear: call it after
 *	set_gdt_desc_limit(), which sets the bit.
 * SEE ALSO:
 ****************************************************************************/

bool set_gdt_desc_access( uint16 desc, uint8 acc )
{
	int i;

	for ( i = 0; i < MAX_CPU_COUNT; i++ )
	{
		struct i3Desc *psDesc = &g_asProcessorDescs[i].pi_asGDT[desc >> 3];

		psDesc->desc_acc = acc;
		if ( ( acc & 0x10 ) == 0 )
		{
			psDesc->desc_lmh &= 0x8f;
		}
	}
	return ( true );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

uint8 get_gdt_desc_access( uint16 desc )
{
	return ( g_asProcessorDescs[get_processor_id()].pi_asGDT[desc >> 3].desc_acc );
}

/** Loads a processor's GDT and task register
 * \par Description:
 * Called on the processor itself: on the boot processor once init_apic()
 * knows its number, on another when it starts.
 * From then on get_processor_id() gives its number.
 * \param nCPU	The processor's number
 ****************************************************************************/
void load_processor_gdt( int nCPU )
{
	DescriptorTable_s sGDT;

	sGDT.Base = ( uint32 )g_asProcessorDescs[nCPU].pi_asGDT;
	sGDT.Limit = sizeof( g_asProcessorDescs[nCPU].pi_asGDT ) - 1;
	SetGDT( &sGDT );
	__asm__ __volatile__( "mov %0,%%fs"::"r"( ( uint32 )FS_PROCESSOR ) );
	SetTR( ( 8 + nCPU ) << 3 );
}

#define MSR_PAT 0x277
#define MTRR_ENABLED ( 1U << 11 )

struct framebuffer_cache g_sFramebufferCache;
static uint32 g_nDefaultType;
static unsigned int g_nPhysicalBits;

static unsigned int physical_address_bits( void )
{
	unsigned int anID[4];
	unsigned int nBits = 36;

	read_cpu_id( 0x80000000, anID );
	if ( anID[0] >= 0x80000008 )
	{
		read_cpu_id( 0x80000008, anID );
		nBits = anID[0] & 255;
	}
	return nBits;
}

/* Hyper-V's synthetic display uses host-backed memory. Keep the platform
 * type on this guest: WC makes the server's screen reads extremely slow. */
static bool hyperv_display( void )
{
	unsigned int anID[4];
	read_cpu_id( 1, anID );
	if ( !( anID[2] & ( 1U << 31 ) ) )
		return false;
	read_cpu_id( 0x40000000, anID );
	if ( anID[0] < 0x40000001 || memcmp( &anID[1], "Microsoft Hv", 12 ) )
		return false;
	read_cpu_id( 0x40000001, anID );
	return anID[0] == 0x31237648; /* Hv#1 */
}

static bool have_pat( void )
{
	unsigned int anID[4];
	read_cpu_id( 1, anID );
	return ( anID[3] & ( 1 << 5 ) ) && ( anID[3] & ( 1 << 16 ) );
}

/* Called once per CPU at startup before any framebuffer PTE is installed.
 * PWT alone was unused. Preserve the other seven PAT slots, including the
 * default for all existing kernel and application pages. */
static bool install_cache_types( bool bMTRR )
{
	uint32 nCR0, nCR4, nLow, nHigh;
	uint32 nFlags = cli();
	bool bOK = true;

	asm volatile( "mov %%cr0,%0" : "=r"( nCR0 ) );
	asm volatile( "mov %%cr4,%0" : "=r"( nCR4 ) );
	asm volatile( "mov %0,%%cr0; wbinvd" :: "r"( ( nCR0 | ( 1U << 30 ) ) & ~( 1U << 29 ) ) : "memory" );
	asm volatile( "mov %0,%%cr4" :: "r"( nCR4 & ~X86_CR4_PGE ) : "memory" );
	flush_tlb();
	if ( bMTRR )
	{
		wrmsr( MSR_REG_MTRR_DEFTYPE, 0, 0 );
		for ( int i = 0; i < g_sSysBase.ex_sMTRR.nNumDesc; ++i )
		{
			struct i3MTRRDesc *ps = &g_sSysBase.ex_sMTRR.sDesc[i];
			wrmsr( MSR_REG_MTRR_BASE( i ), ps->nBaseLow, ps->nBaseHigh );
			wrmsr( MSR_REG_MTRR_MASK( i ), ps->nMaskLow, ps->nMaskHigh );
			rdmsr( MSR_REG_MTRR_BASE( i ), nLow, nHigh );
			bOK &= nLow == ps->nBaseLow && nHigh == ps->nBaseHigh;
			rdmsr( MSR_REG_MTRR_MASK( i ), nLow, nHigh );
			bOK &= nLow == ps->nMaskLow && nHigh == ps->nMaskHigh;
		}
		wrmsr( MSR_REG_MTRR_DEFTYPE, g_nDefaultType, 0 );
	}
	if ( g_sFramebufferCache.bPAT )
	{
		rdmsr( MSR_PAT, nLow, nHigh );
		wrmsr( MSR_PAT, ( nLow & ~0xff00U ) | ( CACHE_WC << 8 ), nHigh );
		rdmsr( MSR_PAT, nLow, nHigh );
		bOK &= ( ( nLow >> 8 ) & 255 ) == CACHE_WC;
	}
	asm volatile( "wbinvd" ::: "memory" );
	flush_tlb();
	asm volatile( "mov %0,%%cr0; mov %1,%%cr4" :: "r"( nCR0 ), "r"( nCR4 ) : "memory" );
	put_cpu_flags( nFlags );
	return bOK;
}

bool init_ap_cache( void )
{
	if ( g_sFramebufferCache.bPAT && !have_pat() )
		return false;
	if ( g_sSysBase.ex_sMTRR.nNumDesc )
	{
		unsigned int anID[4], nLow, nHigh;
		read_cpu_id( 1, anID );
		if ( !( anID[3] & ( 1 << 12 ) ) || !( anID[3] & ( 1 << 5 ) ) || physical_address_bits() != g_nPhysicalBits )
			return false;
		rdmsr( MSR_REG_MTRR_CAP, nLow, nHigh );
		if ( ( nLow & MSR_REG_MTRR_CAP_NUM ) != g_sSysBase.ex_sMTRR.nNumDesc ||
		     !( nLow & MSR_REG_MTRR_CAP_WRCOMP ) )
			return false;
		return install_cache_types( true );
	}
	return !g_sFramebufferCache.bPAT || install_cache_types( false );
}

/**
 * Lists the mtrr descriptors
 * \internal
 * \ingroup CPU
 * \param argc the number of arguments in the debug command.
 * \param argv an array of pointers to the arguments in the debug command.
 * \author Arno Klenke (arno_klenke@yahoo.de)
 */
static void db_list_mtrrs( int argc, char **argv )
{
	for( int i = 0; i < g_sSysBase.ex_sMTRR.nNumDesc; i++ )
	{
		if ( !( g_sSysBase.ex_sMTRR.sDesc[i].nMaskLow & MTRR_VALID ) )
			continue;
		const char* zType[] = { "Uncached", "Write combining", "", "", "Write through",
									"Write protected", "Write back" };
		dbprintf( DBP_DEBUGGER, "%x -> %x (%s)\n", ( g_sSysBase.ex_sMTRR.sDesc[i].nBaseLow & 0xfffff000 ),
				( g_sSysBase.ex_sMTRR.sDesc[i].nBaseLow & 0xfffff000 ) + (uint)~( ( g_sSysBase.ex_sMTRR.sDesc[i].nMaskLow & 0xfffff000UL ) - 1 ), 
				zType[( g_sSysBase.ex_sMTRR.sDesc[i].nBaseLow & 0xff ) % 7] );
	}
}


/**
 *  Enables the MMU and reads the MTRR descriptors
 * \internal
 * \ingroup CPU
 * \author Arno Klenke (arno_klenke@yahoo.de)
 */
void enable_mmu( void )
{
	unsigned int nDummy;
	int i;
	
	/* Enable the mmu */
	g_asProcessorDescs[get_processor_id()].pi_sTSS.cr3 = ( uint32 * )g_psKernelSeg->mc_pPageDir;
	__asm__ __volatile__( "movl %%cr0,%0; orl $0x80010000,%0; movl %0,%%cr0" : "=r" (nDummy) );	// set PG & WP bit in cr0
	
	struct i3MTRRDescrTable *psTable = &g_sSysBase.ex_sMTRR;
	struct framebuffer_cache *psFb = &g_sFramebufferCache;
	BootFramebuffer_s sBoot;

	if ( g_asProcessorDescs[g_nBootCPU].pi_bHaveMTRR )
	{
		g_nPhysicalBits = physical_address_bits();
		rdmsr( MSR_REG_MTRR_CAP, psTable->nNumDesc, nDummy );
		psTable->nNumDesc &= MSR_REG_MTRR_CAP_NUM;
		if ( psTable->nNumDesc > sizeof( psTable->sDesc ) / sizeof( psTable->sDesc[0] ) )
			psTable->nNumDesc = 0;
		rdmsr( MSR_REG_MTRR_DEFTYPE, g_nDefaultType, nDummy );
		for ( i = 0; i < psTable->nNumDesc; i++ )
		{
			rdmsr( MSR_REG_MTRR_BASE( i ), psTable->sDesc[i].nBaseLow, psTable->sDesc[i].nBaseHigh );
			rdmsr( MSR_REG_MTRR_MASK( i ), psTable->sDesc[i].nMaskLow, psTable->sDesc[i].nMaskHigh );
		}
		register_debug_cmd( "ls_mtrr", "list all mtrr entries.", db_list_mtrrs );
	}
	if ( get_boot_framebuffer( &sBoot ) < 0 || !sBoot.bf_nHeight || !sBoot.bf_nPitch || !sBoot.bf_nWidth ||
	     sBoot.bf_nAddress < g_sSysBase.ex_nTotalPageCount * PAGE_SIZE ||
	     ( uint64 )sBoot.bf_nPitch * sBoot.bf_nHeight > ( 1ULL << 32 ) - sBoot.bf_nAddress )
		return;

	if ( hyperv_display() )
	{
		printk( "framebuffer cache: Hyper-V platform default\n" );
		return;
	}
	psFb->nBase = sBoot.bf_nAddress & PAGE_MASK;
	psFb->nSize = ( ( sBoot.bf_nAddress - psFb->nBase ) + sBoot.bf_nPitch * sBoot.bf_nHeight + PAGE_SIZE - 1 ) & PAGE_MASK;
	psFb->bPAT = have_pat();
	if ( psFb->bPAT && !install_cache_types( false ) )
		psFb->bPAT = false;
	if ( psFb->bPAT )
		psFb->nWCSize = psFb->nSize;
	else if ( psTable->nNumDesc && ( g_nDefaultType & MTRR_ENABLED ) &&
	          reserve_wc( psTable, psFb->nBase, psFb->nSize, g_nPhysicalBits ) )
	{
		if ( !install_cache_types( true ) )
			panic( "Cannot verify framebuffer MTRRs\n" );
		psFb->nWCSize = psFb->nSize;
	}
	printk( "framebuffer cache: %s %08x %u bytes\n", psFb->bPAT ? "PAT" :
	        psFb->nWCSize ? "MTRR" : "UC", psFb->nBase, psFb->nSize );
}

/**
 *  Initializes the intel descriptors for code and data segments.
 * \internal
 * \ingroup CPU
 * \author Arno Klenke (arno_klenke@yahoo.de)
 */
void init_descriptors()
{
	struct i3DescrTable IDT;
	int i;
	
	/* Init the code and data descriptors */
	IDT.Base = ( uint32 )g_sSysBase.ex_IDT;
	IDT.Limit = 0x7ff;
	SetIDT( &IDT );


	set_gdt_desc_base( CS_KERNEL, 0x00000000 );
	set_gdt_desc_limit( CS_KERNEL, 0xffffffff );
	set_gdt_desc_access( CS_KERNEL, 0x9a );

	set_gdt_desc_base( DS_KERNEL, 0x00000000 );
	set_gdt_desc_limit( DS_KERNEL, 0xffffffff );
	set_gdt_desc_access( DS_KERNEL, 0x92 );

	set_gdt_desc_base( CS_USER, 0x00000000 );
	set_gdt_desc_limit( CS_USER, 0xffffffff );
	set_gdt_desc_access( CS_USER, 0xfa );

	set_gdt_desc_base( DS_USER, 0x00000000 );
	set_gdt_desc_limit( DS_USER, 0xffffffff );
	set_gdt_desc_access( DS_USER, 0xf2 );

	/* Thread-local storage, which lies below the base that DoSchedule()
	 * gives the descriptor of each processor */
	set_gdt_desc_base( GS_TLS, 0x00000000 );
	set_gdt_desc_limit( GS_TLS, 0xffffffff );
	set_gdt_desc_access( GS_TLS, 0xf2 );

	/* The processor's own data: the base is how far it is from the first one's */
	for ( i = 0; i < MAX_CPU_COUNT; i++ )
	{
		g_asProcessorDescs[i].pi_nNumber = i;
		set_cpu_gdt_desc_base( i, FS_PROCESSOR, i * sizeof( ProcessorInfo_s ) );
	}
	set_gdt_desc_limit( FS_PROCESSOR, 0xffffffff );
	set_gdt_desc_access( FS_PROCESSOR, 0x92 );
	
	/* Initialize the TSS descriptors for every CPU */
	for ( i = 0; i < MAX_CPU_COUNT; i++ )
	{
		TaskStateSeg_s* psTSS = &g_asProcessorDescs[i].pi_sTSS;
		
		memset( psTSS, 0, sizeof( TaskStateSeg_s ) );

		psTSS->cs = CS_KERNEL;
		psTSS->ss = DS_KERNEL;
		psTSS->ds = DS_KERNEL;
		psTSS->es = DS_KERNEL;
		psTSS->fs = FS_PROCESSOR;
		psTSS->gs = DS_KERNEL;
		psTSS->eflags = 0x203246;

		psTSS->cr3 = 0;
		psTSS->ss0 = DS_KERNEL;
		psTSS->esp0 = g_anKernelStackEnd;
		psTSS->IOMapBase = 104;
		
		set_gdt_desc_limit( ( 8 + i ) << 3, 0xffff );
		set_gdt_desc_base( ( 8 + i ) << 3, ( uint32 )psTSS );
		set_gdt_desc_access( ( 8 + i ) << 3, 0x89 );
	}

	
	/* Until init_apic() knows the boot processor's number, it uses the first
	 * GDT and is number 0. */
	IDT.Base = ( uint32 )g_asProcessorDescs[0].pi_asGDT;
	IDT.Limit = sizeof( g_asProcessorDescs[0].pi_asGDT ) - 1;
	SetGDT( &IDT );
	__asm__ volatile ( "mov %0,%%ds;mov %0,%%es;mov %0,%%gs;mov %0,%%ss;"::"r" ( 0x18 ) );
	__asm__ volatile ( "mov %0,%%fs"::"r"( ( uint32 )FS_PROCESSOR ) );
}
 
 
