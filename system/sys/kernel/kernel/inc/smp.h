/*
 *  The Syllable kernel
 *  Copyright (C) 2006 Kristian Van Der Vliet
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

#ifndef __F_SMP_H__
#define __F_SMP_H__

#include <kernel/types.h>

#include <inc/typedefs.h>
#include <inc/intel.h>
#include <inc/apic.h>

/* Each processor has a GDT of its own, as on Linux, so that the descriptor of
 * thread-local storage (GS_TLS) can be that of the thread it runs. Entries: 0
 * null, 1 to 4 the code and data descriptors, 6 thread-local storage, 7 the
 * processor's own data (FS_PROCESSOR), from 8 the TSS of every processor, then
 * the double fault's TSS (kasan.c). */
#define GDT_ENTRY_COUNT		( 8 + MAX_CPU_COUNT + 1 )

typedef struct
{
	struct i3Desc pi_asGDT[GDT_ENTRY_COUNT] __attribute__ ( ( aligned( 8 ) ) );
	int pi_nNumber;	/* its place in g_asProcessorDescs */
	int pi_nAcpiId;
	char pi_anVendorID[16];
	char pi_zName[255];
	uint64 pi_nCoreSpeed;
	uint64 pi_nBusSpeed;
	uint32 pi_nDelayCount;
	int64 pi_nCPUTime; /* Time of last schedule */	
	int pi_nFamily;
	int pi_nModel;
	int pi_nAPICVersion;
	Thread_s *pi_psCurrentThread;
	Thread_s *pi_psIdleThread;
	bigtime_t pi_nIdleTime;
	TaskStateSeg_s pi_sTSS;	/* Intel 386 specific task state buffer */
	bool pi_bIsPresent;
	bool pi_bIsRunning;
	bool pi_bHaveFXSR; 		/* CPU has fast FPU save and restore */
	bool pi_bHaveXMM;		/* CPU has SSE extensions */
	bool pi_bHaveMTRR;		/* CPU has MTRRs */
	bool pi_bArat;			/* its local APIC timer runs in every sleep state */
	uint32 pi_nFeatures;
} ProcessorInfo_s;

/* Kernel-global variables */
extern ProcessorInfo_s g_asProcessorDescs[MAX_CPU_COUNT];
extern int g_nBootCPU;
extern int g_nActiveCPUCount;

extern bool g_bAPICPresent;

typedef struct
{
	uint32 tc_nJmpInstr;
	uint32 tc_nKernelEntry;
	uint32 tc_nKernelStack;
	uint32 tc_nKernelDS;
	uint32 tc_nKernelCS;
	uint32 tc_nGdt;		/* Pointer to global descriptor table */
} SmpTrampolineCfg_s;

/* This is the number of bits of precision for pi_nDelayCount.  Each bit takes on average 1.5 / INT_FREQ
   seconds.  This is a little better than 1%. */
#define LPS_PREC 8;

/* In the kernel %fs has FS_PROCESSOR, whose base in each processor's GDT is how far its
 * ProcessorInfo_s is from the first one, as Linux has it for its per-processor data. Every way
 * into the kernel loads it (syscall.s), and load_processor_gdt() when a processor starts. Until
 * init_descriptors() %fs is flat and gives the first one. */
#define READ_PROCESSOR_FIELD( field )	\
({	\
	__typeof__( g_asProcessorDescs[0].field ) __nValue;	\
	__asm__ __volatile__( "movl %%fs:%1,%0" : "=r"( __nValue ) : "m"( g_asProcessorDescs[0].field ) );	\
	__nValue;	\
})

static inline int get_processor_id( void )
{
	return( READ_PROCESSOR_FIELD( pi_nNumber ) );
}

static inline volatile ProcessorInfo_s* get_processor( void )
{
	return( &g_asProcessorDescs[get_processor_id()] );
}

/* XXXKV */
#define barrier()	__asm__ __volatile( "": : :"memory")

#define mb()		__asm__ __volatile__( "lock; addl $0, 0(%%esp)": : :"memory")
#define rmb()		barrier()
#define wmb()		mb()

int logical_to_physical_cpu_id( int nLogicalID );

void init_smp( bool bInitSMP, bool bScanACPI );
void boot_ap_processors( void );
void shutdown_ap_processors( void );
void shutdown_processor( void );
extern volatile bool g_bPanicStop;
void smp_stop_others( void );
void smp_stopped_by_panic( void );
bigtime_t get_cpu_time( int );

#endif	/* __F_SMP_H__ */

