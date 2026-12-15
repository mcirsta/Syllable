/*
 *	Precise Delay Loops for i386
 *
 *	Copyright (C) 1993 Linus Torvalds
 *	Copyright (C) 1997 Martin Mares <mj@atrey.karlin.mff.cuni.cz>
 *
 *	The __delay function must _NOT_ be inlined as its execution time
 *	depends wildly on alignment on many x86 processors. The additional
 *	jump magic is needed to get the timing stable on all the CPU's
 *	we have to worry about.
 *
 *	Modified to fit into the AtheOS kernel by Kurt Skauen 08 Jan 2000
 */

#include <kernel/types.h>
#include <kernel/smp.h>
#include <kernel/udelay.h>

#include <inc/smp.h>
#include <inc/pit_timer.h>

void __delay( unsigned long loops )
{
	int d0;
	__asm__ __volatile__( "\tjmp 1f\n" ".align 16\n" "1:\tjmp 2f\n" ".align 16\n" "2:\tdecl %0\n\tjns 2b":"=&a"( d0 ):"0"( loops ) );
}

inline void __const_udelay( unsigned long xloops )
{
	int d0;
	xloops *= 4;
	__asm__( "mull %0" : "=d"( xloops ), "=&a"( d0 ) : "1"( xloops ), "0"( g_asProcessorDescs[g_nBootCPU].pi_nDelayCount * ( INT_FREQ / 4 ) ) );
	__delay( ++xloops );
}

void __udelay( unsigned long usecs )
{
	uint64 nWait;
	uint64 nGone = 0;
	uint32 nLast;

	if ( pm_timer_present() == false )
	{
		__const_udelay( usecs * 0x000010c7 );	/* 2**32 / 1000000 (rounded up) */
		return;
	}

	/* The ACPI PM timer keeps the time also when the loop's calibration
	 * was disturbed: on a busy host it can come out 30 times too low, and
	 * the delays as much too short. Two counts more: the division rounds
	 * down, and the count that runs now has partly gone by. */
	nLast = pm_timer_read();
	nWait = ( uint64 )usecs * PM_TIMER_FREQ / 1000000 + 2;
	while ( nGone < nWait )
	{
		uint32 nSince = pm_timer_since( nLast );

		nGone += nSince;
		nLast += nSince;
	}
}

void __ndelay( unsigned long nsecs )
{
	__const_udelay( nsecs * 0x00005 );	/* 2**32 / 1000000000 (rounded up) */
}
