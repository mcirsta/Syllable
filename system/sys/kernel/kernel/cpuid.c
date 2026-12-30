/*
 *  The Syllable kernel
 *  Intel cpuid support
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
#include <kernel/sysinfo.h>
#include <kernel/stdlib.h>
#include <kernel/kdebug.h>

#include <inc/scheduler.h>
#include <inc/sysbase.h>
#include <inc/areas.h>

/* AT_HWCAP uses CPUID.1:EDX bit positions, not CPU_FEATURE_*.
 * Only advertise facilities we make available on every running CPU. */
enum {
	HW_FPU = 1u << 0, HW_TSC = 1u << 4, HW_CX8 = 1u << 8,
	HW_CMOV = 1u << 15, HW_MMX = 1u << 23, HW_FXSR = 1u << 24,
	HW_SSE = 1u << 25, HW_SSE2 = 1u << 26,
	HW_BASE = HW_FPU | HW_TSC | HW_CX8 | HW_CMOV
};
uint32 g_nUserHwcap;
uint32 g_nMxcsrMask;
static bool g_bRdrand, g_bRdseed;

extern uint32 g_anKernelStackEnd[];
extern bool g_bDisableSMP;

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/
void read_cpu_id( unsigned int nReg, unsigned int *pData )
{
	/* Read CPU ID */
	__asm __volatile( "cpuid" : "=a"( pData[0] ), "=b"( pData[1] ), "=c"( pData[2] ), "=d"( pData[3] ):"0"( nReg ), "2"( 0 ) );
}


/* libstdc++ chooses a random_device function using local CPUID and can
 * call it on another CPU later. Match both flags in both directions. */
static bool has_rdseed( uint32 nMaxLeaf )
{
	uint32 anRegs[4];
	if ( nMaxLeaf < 7 )
		return false;
	read_cpu_id( 7, anRegs );
	return ( anRegs[1] & ( 1u << 18 ) ) != 0;
}

static uint32 user_hwcap( uint32 nEDX )
{
	uint32 nCaps = nEDX & ( HW_BASE | HW_MMX | HW_FXSR );
	if ( ( nCaps & HW_FXSR ) && ( nEDX & HW_SSE ) )
		nCaps |= nEDX & ( HW_SSE | HW_SSE2 );
	return nCaps;
}

static uint32 extended_features( void )
{
	uint32 anRegs[4], nFeatures = 0;

	read_cpu_id( 0x80000000, anRegs );
	if ( anRegs[0] >= 0x80000001 )
	{
		read_cpu_id( 0x80000001, anRegs );
		if ( anRegs[3] & ( 1u << 22 ) )
			nFeatures |= CPU_FEATURE_MMX2;
		if ( anRegs[3] & ( 1u << 31 ) )
			nFeatures |= CPU_FEATURE_3DNOW;
		if ( anRegs[3] & ( 1u << 30 ) )
			nFeatures |= CPU_FEATURE_3DNOWEX;
	}
	return nFeatures;
}

/* Once at startup, before a CPU runs any threads. FXSAVE can leave
 * the mask zero on older processors. The architectural default omits DAZ. */
static __attribute__((noinline)) uint32 cpu_mxcsr_mask( void )
{
	struct i3FXSave_t sState __attribute__((aligned(16)));
	uint32 nCR0;

	sState.mxcsr_mask = 0;

	__asm__ volatile ( "mov %%cr0,%0; clts; fxsave %1; mov %0,%%cr0"
		: "=&r"( nCR0 ), "+m"( sState ) : : "memory" );
	return sState.mxcsr_mask ? sState.mxcsr_mask & 0xffff : 0xffbf;
}

/* Keep one register format and one set of usable instructions across
 * migrations. Additional features of a secondary CPU stay unadvertised. */
bool init_ap_features( int nCPU )
{
	uint32 anRegs[4], nCaps;
	uint32 nExtra = g_asProcessorDescs[g_nBootCPU].pi_nFeatures &
		( CPU_FEATURE_MMX2 | CPU_FEATURE_3DNOW | CPU_FEATURE_3DNOWEX );

	read_cpu_id( 1, anRegs );
	nCaps = user_hwcap( anRegs[3] );
	if ( ( nCaps & g_nUserHwcap ) != g_nUserHwcap ||
	     ( ( anRegs[2] & ( 1u << 30 ) ) != 0 ) != g_bRdrand )
		return false;
	if ( nCaps & HW_SSE )
		nExtra &= ~CPU_FEATURE_MMX2;
	if ( nExtra && ( extended_features() & nExtra ) != nExtra )
		return false;

	if ( g_nUserHwcap & HW_FXSR )
		set_in_cr4( X86_CR4_OSFXSR );
	if ( g_nUserHwcap & HW_SSE )
	{
		set_in_cr4( X86_CR4_OSXMMEXCPT );
		if ( ( cpu_mxcsr_mask() & g_nMxcsrMask ) != g_nMxcsrMask )
			return false;
	}
	read_cpu_id( 0, anRegs );
	if ( has_rdseed( anRegs[0] ) != g_bRdseed )
		return false;
	if ( anRegs[0] >= 6 )
	{
		read_cpu_id( 6, anRegs );
		g_asProcessorDescs[nCPU].pi_bArat = ( anRegs[0] & ( 1 << 2 ) ) != 0;
	}
	return true;
}

//****************************************************************************/
/** Reads the cpuid and enables features like SSE.
 * Called by init_kernel() (init.c).
 * \internal
 * \ingroup CPU
 * \author Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void init_cpuid( void )
{
	/* Save cpu name and features ( from mplayer ) */
	unsigned int nRegs[4];
	unsigned int nRegs2[4];
	unsigned int nRegs3[4];
	char zVendor[17];
	int i;
	uint nCPUid = 0;
	#define CPUID_FAMILY	( ( nRegs2[0] >> 8 ) & 0x0F )
	#define CPUID_MODEL		( ( nRegs2[0] >> 4 ) & 0x0F )
	
	
	for ( i = 0; i < MAX_CPU_COUNT; i++ )
	{
		memset( &g_asProcessorDescs[i], 0, sizeof( g_asProcessorDescs[i] ) );
		g_asProcessorDescs[i].pi_nAcpiId = -1;
		strcpy( g_asProcessorDescs[i].pi_zName, "Unknown" );
		g_asProcessorDescs[i].pi_nFeatures = CPU_FEATURE_NONE;
	}


	/* Warning : We do not check if the CPU supports CPUID
	   ( Not a problem because all CPUs > 486 support it ) */
	read_cpu_id( 0x00000000, nRegs );
	sprintf( zVendor, "%.4s%.4s%.4s", ( char * )( nRegs + 1 ), ( char * )( nRegs + 3 ), ( char * )( nRegs + 2 ) );
	strncpy( g_asProcessorDescs[g_nBootCPU].pi_anVendorID, zVendor, 16 );
	
	if ( nRegs[0] < 1 )
		panic( "Syllable needs an i686 CPU with CPUID" );
	else
	{
		read_cpu_id( 0x00000001, nRegs2 );
		g_nUserHwcap = user_hwcap( nRegs2[3] );
		if ( ( g_nUserHwcap & HW_BASE ) != HW_BASE )
			panic( "Syllable needs i686 with FPU, TSC, CMPXCHG8B and CMOV" );
		g_bRdseed = has_rdseed( nRegs[0] );
		g_bRdrand = ( nRegs2[2] & ( 1u << 30 ) ) != 0;
		g_asProcessorDescs[g_nBootCPU].pi_nFamily = CPUID_FAMILY;
		g_asProcessorDescs[g_nBootCPU].pi_nModel = CPUID_MODEL;		
		if( CPUID_FAMILY == 0x0F )
			g_asProcessorDescs[g_nBootCPU].pi_nFamily += ( nRegs2[0] >> 20 ) & 0xff;
		if( CPUID_FAMILY >= 0x06 )
			g_asProcessorDescs[g_nBootCPU].pi_nModel += ( ( nRegs2[0] >> 16 ) & 0x0f ) << 4;
		nCPUid = ( CPUID_FAMILY << 4 ) | CPUID_MODEL;
		
			
		if ( g_nUserHwcap & HW_MMX )
			g_asProcessorDescs[g_nBootCPU].pi_nFeatures |= CPU_FEATURE_MMX;
		if ( g_nUserHwcap & HW_FXSR )
			g_asProcessorDescs[g_nBootCPU].pi_nFeatures |= CPU_FEATURE_FXSAVE;
		if ( g_nUserHwcap & HW_SSE ) {
			g_asProcessorDescs[g_nBootCPU].pi_nFeatures |= CPU_FEATURE_SSE;
			g_asProcessorDescs[g_nBootCPU].pi_nFeatures |= CPU_FEATURE_MMX2;
		}
		if ( g_nUserHwcap & HW_SSE2 )
			g_asProcessorDescs[g_nBootCPU].pi_nFeatures |= CPU_FEATURE_SSE2;
		
		if ( nRegs2[3] & ( 1 << 9 ) )
			g_asProcessorDescs[g_nBootCPU].pi_nFeatures |= CPU_FEATURE_APIC;
		if ( ( nRegs2[3] & ( 1 << 5 ) ) && ( nRegs2[3] & ( 1 << 12 ) ) )
			g_asProcessorDescs[g_nBootCPU].pi_bHaveMTRR = true;
	}
	/* ARAT: the local APIC timer runs on while the processor sleeps, in
	   every C-state (timer.c apic_timer_started()) */
	if ( nRegs[0] >= 0x00000006 )
	{
		unsigned int nRegs6[4];

		read_cpu_id( 0x00000006, nRegs6 );
		g_asProcessorDescs[g_nBootCPU].pi_bArat = ( nRegs6[0] & ( 1 << 2 ) ) != 0;
	}
	if ( g_nUserHwcap & HW_MMX )
		g_asProcessorDescs[g_nBootCPU].pi_nFeatures |= extended_features();
	/* Find out CPU name */
	read_cpu_id( 0x80000000, nRegs3 );
	if ( nRegs3[0] >= 0x80000004 )
	{
		memset( g_asProcessorDescs[g_nBootCPU].pi_zName, 0, 255 );
		read_cpu_id( 0x80000002, (unsigned int* )&g_asProcessorDescs[g_nBootCPU].pi_zName[0] );
		read_cpu_id( 0x80000003, (unsigned int* )&g_asProcessorDescs[g_nBootCPU].pi_zName[16] );
		read_cpu_id( 0x80000004, (unsigned int* )&g_asProcessorDescs[g_nBootCPU].pi_zName[32] );
	}
	
	
	printk( "CPU: %s (family 0x%x model 0x%x)\n", g_asProcessorDescs[g_nBootCPU].pi_zName, g_asProcessorDescs[g_nBootCPU].pi_nFamily,
												g_asProcessorDescs[g_nBootCPU].pi_nModel );
	
	if ( g_asProcessorDescs[g_nBootCPU].pi_nFeatures & CPU_FEATURE_MMX )
		kerndbg( KERN_DEBUG, "MMX supported\n" );
	if ( g_asProcessorDescs[g_nBootCPU].pi_nFeatures & CPU_FEATURE_MMX2 )
		kerndbg( KERN_DEBUG, "MMX2 supported\n" );
	if ( g_asProcessorDescs[g_nBootCPU].pi_nFeatures & CPU_FEATURE_3DNOW )
		kerndbg( KERN_DEBUG, "3DNOW supported\n" );
	if ( g_asProcessorDescs[g_nBootCPU].pi_nFeatures & CPU_FEATURE_3DNOWEX )
		kerndbg( KERN_DEBUG, "3DNOWEX supported\n" );
	if ( g_asProcessorDescs[g_nBootCPU].pi_nFeatures & CPU_FEATURE_FXSAVE )
	{
		// enable fast FPU save and restore
		g_asProcessorDescs[g_nBootCPU].pi_bHaveFXSR = true;
		set_in_cr4( X86_CR4_OSFXSR );
		kerndbg( KERN_DEBUG, "FXSAVE supported\n" );

		if ( g_asProcessorDescs[g_nBootCPU].pi_nFeatures & CPU_FEATURE_SSE )
		{
			// enable SSE support
			g_asProcessorDescs[g_nBootCPU].pi_bHaveXMM = true;
			set_in_cr4( X86_CR4_OSXMMEXCPT );
			g_nMxcsrMask = cpu_mxcsr_mask();
			kerndbg( KERN_DEBUG, "SSE supported\n" );
		}
		if ( g_asProcessorDescs[g_nBootCPU].pi_nFeatures & CPU_FEATURE_SSE2 )
			kerndbg( KERN_DEBUG, "SSE2 supported\n" );
	}
	if( !( g_asProcessorDescs[g_nBootCPU].pi_nFeatures & CPU_FEATURE_APIC ) 
		&& !strcmp( "GenuineIntel", zVendor ) && ( nCPUid >= 0x60 ) && !g_bDisableSMP )
	{
		// enable local apic by using the msr registers
		uint32 nLow, nHigh;
		rdmsr( MSR_REG_APICBASE, nLow, nHigh );
		if (!( nLow & MSR_REG_APICBASE_ENABLE ) ) {
			nLow &= ~MSR_REG_APICBASE_BASE;
			nLow |= MSR_REG_APICBASE_ENABLE | 0xFEE00000;		
			wrmsr( MSR_REG_APICBASE, nLow, nHigh );
			g_asProcessorDescs[g_nBootCPU].pi_nFeatures |= CPU_FEATURE_APIC;
		}
	}
	if ( g_asProcessorDescs[g_nBootCPU].pi_nFeatures & CPU_FEATURE_APIC )
	{
		kerndbg( KERN_DEBUG, "APIC present\n" );
	}
	if ( g_asProcessorDescs[g_nBootCPU].pi_bHaveMTRR )
	{
		/* Check if we support write combining */
		rdmsr( MSR_REG_MTRR_CAP, nRegs[0], nRegs[3] );
		if( !( nRegs[0] & MSR_REG_MTRR_CAP_WRCOMP ) )
		{
			g_asProcessorDescs[g_nBootCPU].pi_bHaveMTRR = false;
		}
	}
	
	/* The APIC can renumber the boot CPU. Seed its possible slots;
	 * each AP must validate this feature set before going online. */
	for ( i = 0; i < MAX_CPU_COUNT; i++ )
	{
		if ( i == g_nBootCPU )
			continue;
		strcpy( g_asProcessorDescs[i].pi_zName, g_asProcessorDescs[g_nBootCPU].pi_zName );
		strncpy( g_asProcessorDescs[i].pi_anVendorID, g_asProcessorDescs[g_nBootCPU].pi_anVendorID, 16 );
		g_asProcessorDescs[i].pi_nFamily = g_asProcessorDescs[g_nBootCPU].pi_nFamily;
		g_asProcessorDescs[i].pi_nModel = g_asProcessorDescs[g_nBootCPU].pi_nModel;
		g_asProcessorDescs[i].pi_nFeatures = g_asProcessorDescs[g_nBootCPU].pi_nFeatures;
		g_asProcessorDescs[i].pi_bHaveFXSR = g_asProcessorDescs[g_nBootCPU].pi_bHaveFXSR;
		g_asProcessorDescs[i].pi_bHaveXMM = g_asProcessorDescs[g_nBootCPU].pi_bHaveXMM;
		g_asProcessorDescs[i].pi_bHaveMTRR = g_asProcessorDescs[g_nBootCPU].pi_bHaveMTRR;
	}
}




