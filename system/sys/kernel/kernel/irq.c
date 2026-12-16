
/*
 *  The AtheOS kernel
 *  Copyright (C) 1999  Kurt Skauen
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

#include <kernel/random.h>
#include <kernel/debugcheck.h>
#include <kernel/types.h>
#include <kernel/irq.h>
#include <kernel/isa_io.h>
#include <kernel/smp.h>
#include <kernel/spinlock.h>
#include <kernel/malloc.h>
#include <kernel/kdebug.h>
#include <posix/errno.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/io_ports.h>
#include <inc/smp.h>
#include <inc/apic.h>
#include <inc/ioapic.h>

static IrqAction_s *g_psIrqHandlerLists[IRQ_COUNT] = { 0, };

/* For the handler lists, g_anIrqRunning and the queue of bottom handlers:
 * request_irq() and release_irq() may run on any processor while
 * handle_irq() runs on the boot processor. handle_irq() calls the top
 * handlers without it, counted in g_anIrqRunning, and the bottom handlers
 * without it, marked IRQF_BH_ACTIVE; release_irq() waits for both, as
 * Linux's free_irq() does with synchronize_irq(), so that a handler is not
 * called once release_irq() has returned. Taken with interrupts off. */
static SPIN_LOCK( g_sIrqLock, "irq_lock" );
static int g_anIrqRunning[IRQ_COUNT];	/* walks of the list under way */

/* The bottom handlers to call, a ring: NULL for one released meanwhile */
#define BOTTOM_QUEUE_SIZE	1024
static IrqAction_s *g_apsBottomQueue[BOTTOM_QUEUE_SIZE];
static uint32 g_nBottomIn;
static uint32 g_nBottomOut;

static unsigned int cached_irq_mask = 0xffff;

/* For cached_irq_mask and the 8259s' registers: one processor may change a
 * mask while another takes an interrupt. Taken with interrupts off. */
static SPIN_LOCK( g_sPicLock, "pic_lock" );

/* Whether the interrupts come through the I/O APIC (init_irq_ioapic()),
 * else through the 8259s */
static bool g_bIoApic = false;

#define __byte(x,y) 	(((uint8*)&(y))[x])
#define cached_21	(__byte(0,cached_irq_mask))
#define cached_A1	(__byte(1,cached_irq_mask))

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void disable_8259A_irq( int irq )
{
	unsigned int mask = 1 << irq;

	spinlock( &g_sPicLock );
	cached_irq_mask |= mask;
	if ( irq & 8 )
	{
		outb( cached_A1, PIC_SLAVE_IMR );
	}
	else
	{
		outb( cached_21, PIC_MASTER_IMR );
	}
	spinunlock( &g_sPicLock );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void enable_8259A_irq( int irq )
{
	unsigned int mask = ~( 1 << irq );

	spinlock( &g_sPicLock );
	cached_irq_mask &= mask;
	if ( irq & 8 )
	{
		outb( cached_A1, PIC_SLAVE_IMR );
	}
	else
	{
		outb( cached_21, PIC_MASTER_IMR );
	}
	spinunlock( &g_sPicLock );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/* Whether there is such an IRQ */
static bool irq_exists( int nIrqNum )
{
	if ( nIrqNum < 0 || nIrqNum >= IRQ_COUNT )
		return ( false );
	return ( g_bIoApic ? ioapic_has_pin( nIrqNum ) : ( nIrqNum < 16 ) );
}

/* With interrupts off */
static void mask_irq( int nIrqNum, bool bMask )
{
	if ( g_bIoApic )
		ioapic_mask_irq( nIrqNum, bMask );
	else if ( bMask )
		disable_8259A_irq( nIrqNum );
	else
		enable_8259A_irq( nIrqNum );
}

void disable_irq_nosync( int nIrqNum )
{
	uint32 nFlags;

	if ( irq_exists( nIrqNum ) == false )
		return;
	nFlags = cli();
	mask_irq( nIrqNum, true );
	put_cpu_flags( nFlags );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void enable_irq( int nIrqNum )
{
	uint32 nFlags;

	if ( irq_exists( nIrqNum ) == false )
		return;
	nFlags = cli();
	mask_irq( nIrqNum, false );
	put_cpu_flags( nFlags );
}

//****************************************************************************/
/** Whether the devices' interrupts come through the I/O APIC, else through
 *  the 8259s. Then a PCI device's interrupt is a global system interrupt
 *  of ACPI (gsi_to_irq()), and ACPI's interrupt model is the APIC's.
 * \ingroup Interrupts
 *****************************************************************************/
bool irq_uses_ioapic( void )
{
	return ( g_bIoApic );
}

//****************************************************************************/
/** The IRQ of one of ACPI's global system interrupts: with the 8259s the
 *  same number, below 16; with the I/O APIC it may differ, where the MADT
 *  moves an ISA interrupt.
 * \return The IRQ, or -EINVAL when there is none
 * \ingroup Interrupts
 *****************************************************************************/
int gsi_to_irq( int nGsi )
{
	if ( g_bIoApic )
		return ( ioapic_gsi_to_irq( nGsi ) );
	return ( ( nGsi >= 0 && nGsi < 16 ) ? nGsi : -EINVAL );
}

//****************************************************************************/
/** Sets how the line of an IRQ signals, for one that the firmware routes, as
 *  ACPI's _PRT does a PCI device's, before it is requested. The 8259s take
 *  the trigger only, in their edge/level control register; their polarity
 *  is fixed.
 * \param nMode	IRQ_MODE_LEVEL and IRQ_MODE_ACTIVE_LOW, or 0 for an edge
 *			active when high
 * \return 0, or -EINVAL when there is no such IRQ
 * \ingroup Interrupts
 *****************************************************************************/
int set_irq_mode( int nIrqNum, uint32 nMode )
{
	uint32 nFlags;
	int nPort;
	uint8 nBit;
	uint8 nValue;

	if ( irq_exists( nIrqNum ) == false )
		return ( -EINVAL );
	if ( g_bIoApic )
		return ( ioapic_set_mode( nIrqNum, nMode ) );

	nPort = 0x4d0 + ( nIrqNum >> 3 );
	nBit = 1 << ( nIrqNum & 7 );
	nFlags = cli();
	spinlock( &g_sPicLock );
	nValue = inb( nPort );
	if ( nMode & IRQ_MODE_LEVEL )
		nValue |= nBit;
	else
		nValue &= ~nBit;
	outb( nValue, nPort );
	spinunlock( &g_sPicLock );
	put_cpu_flags( nFlags );
	return ( 0 );
}


/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int request_irq( int nIrqNum, irq_top_handler *pTopHandler, irq_bottom_handler *pBottomHandler, uint32 nFlags, const char *pzDevName, void *pData )
{
	IrqAction_s *psAction;
	int nEFlags;
	int nError;
	static atomic_t nIrqHandle = ATOMIC_INIT(1);

	if ( irq_exists( nIrqNum ) == false )
	{
		return ( -EINVAL );
	}

	psAction = kmalloc( sizeof( IrqAction_s ), MEMF_KERNEL | MEMF_CLEAR | MEMF_LOCKED | MEMF_OKTOFAIL );

	if ( psAction == NULL )
	{
		return ( -ENOMEM );
	}

	psAction->pTopHandler = pTopHandler;
	psAction->pBottomHandler = pBottomHandler;
	psAction->nFlags = nFlags;
	psAction->nIrqNum = nIrqNum;
	psAction->pzName = pzDevName;
	psAction->pData = pData;
	psAction->psNext = NULL;
	psAction->nHandle = atomic_inc_and_read( &nIrqHandle );


	nEFlags = spinlock_disable( &g_sIrqLock );

	/* handle_irq() walks the list without the lock: psAction is whole
	   before it is in it */
	if ( g_psIrqHandlerLists[nIrqNum] != NULL )
	{
		if ( ( nFlags & SA_SHIRQ ) == 0 || ( g_psIrqHandlerLists[nIrqNum]->nFlags & SA_SHIRQ ) == 0 )
		{
			nError = -EBUSY;
		}
		else
		{
			psAction->psNext = g_psIrqHandlerLists[nIrqNum];
			__asm__ __volatile__( "" : : : "memory" );
			g_psIrqHandlerLists[nIrqNum] = psAction;
			nError = psAction->nHandle;
		}
	}
	else
	{
		g_psIrqHandlerLists[nIrqNum] = psAction;
		nError = psAction->nHandle;
		mask_irq( nIrqNum, false );
		printk( "IRQ %i enabled\n", nIrqNum );
	}

	spinunlock_enable( &g_sIrqLock, nEFlags );

	if ( nError < 0 )
	{
		kfree( psAction );
	}

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int release_irq( int nIrqNum, int nHandle )
{
	IrqAction_s **ppsTmp;
	IrqAction_s *psAction = NULL;
	uint32 nEFlags;
	bool bDone;
	uint32 i;

	if ( irq_exists( nIrqNum ) == false )
	{
		return ( -EINVAL );
	}

	nEFlags = spinlock_disable( &g_sIrqLock );
	for ( ppsTmp = &g_psIrqHandlerLists[nIrqNum]; *ppsTmp != NULL; ppsTmp = &( *ppsTmp )->psNext )
	{
		if ( ( *ppsTmp )->nHandle == nHandle )
		{
			psAction = *ppsTmp;
			*ppsTmp = psAction->psNext;
			break;
		}
	}
	if ( g_psIrqHandlerLists[nIrqNum] == NULL )
	{
		mask_irq( nIrqNum, true );
	}
	spinunlock_enable( &g_sIrqLock, nEFlags );

	if ( psAction == NULL )
	{
		printk( "Error: release_irq() invalid handler %d/%d\n", nIrqNum, nHandle );
		return ( -EINVAL );
	}

	/* A walk of the list that began before may still be at psAction and
	   may yet queue its bottom handler. Once none is, take it out of the
	   queue and wait until its bottom handler is done. The caller must
	   hold nothing that the handlers wait for. */
	do
	{
		nEFlags = spinlock_disable( &g_sIrqLock );
		bDone = false;
		if ( g_anIrqRunning[nIrqNum] == 0 )
		{
			for ( i = g_nBottomOut; i != g_nBottomIn; i++ )
			{
				if ( g_apsBottomQueue[i & ( BOTTOM_QUEUE_SIZE - 1 )] == psAction )
				{
					g_apsBottomQueue[i & ( BOTTOM_QUEUE_SIZE - 1 )] = NULL;
				}
			}
			bDone = ( psAction->nFlags & IRQF_BH_ACTIVE ) == 0;
		}
		spinunlock_enable( &g_sIrqLock, nEFlags );
	}
	while ( bDone == false );

	kfree( psAction );
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * 	Careful! The 8259A is a fragile beast, it pretty
 * 	much _has_ to be done exactly like this (mask it
 * 	first, _then_ send the EOI, and the order of EOI
 * 	to the two 8259s is important!
 *
 * SEE ALSO:
 ****************************************************************************/

static inline void mask_and_ack_8259A( int irq )
{
	spinlock( &g_sPicLock );
	cached_irq_mask |= 1 << irq;
	if ( irq & 8 )
	{
		inb( PIC_SLAVE_IMR );	/* DUMMY */
		outb( cached_A1, PIC_SLAVE_IMR );
		outb( 0x60 + ( irq & 7 ), PIC_SLAVE_CMD );	/* Specific EOI to cascade */
		outb( 0x60 + PIC_CASCADE_IR, PIC_MASTER_CMD );
	}
	else
	{
		inb( PIC_MASTER_IMR );	/* DUMMY */
		outb( cached_21, PIC_MASTER_IMR );
		outb( 0x60 + irq, PIC_MASTER_CMD );
	}
	spinunlock( &g_sPicLock );
}

/* Queues psAction's bottom handler, for handle_irq() to call once the top
   handlers are done. Interrupts are off. */
static void queue_bottom_handler( IrqAction_s *psAction )
{
	spinlock( &g_sIrqLock );
	psAction->nFlags |= IRQF_BH_IN_LIST;
	g_apsBottomQueue[( g_nBottomIn++ ) & ( BOTTOM_QUEUE_SIZE - 1 )] = psAction;
	spinunlock( &g_sIrqLock );
}

/* For an interrupt handled outside the drivers: masked until it is done */
static void mask_and_ack_irq( int nIrqNum )
{
	if ( g_bIoApic )
	{
		ioapic_mask_irq( nIrqNum, true );
		apic_eoi();
	}
	else
		mask_and_ack_8259A( nIrqNum );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

#ifdef SYLLABLE_DEBUG_CHECKS
extern atomic_t g_nDebugBottomHandlers;	/* debugcheck.c */
#endif

void handle_irq( SysCallRegs_s * psRegs, int nIrqNum )
{
	IrqAction_s *psAction;
	IrqAction_s *psFirst;
	Thread_s *psThread = CURRENT_THREAD;
	uint32 nIn;
	bool bNeedSchedule = false;

	if( get_processor_id() != g_nBootCPU )
		printk( "Error: Got hardware interrupt on non boot cpu!\n" );

	if ( psThread != NULL )
	{
		psThread->tr_nIrqDepth++;
	}
	debug_delay_point();
	add_interrupt_randomness( nIrqNum );
	
	
	spinlock( &g_sIrqLock );
	psFirst = g_psIrqHandlerLists[nIrqNum];
	if ( psFirst != NULL )
	{
		g_anIrqRunning[nIrqNum]++;
	}
	spinunlock( &g_sIrqLock );

	if ( NULL != psFirst )
	{
		if ( g_bIoApic == false )
			mask_and_ack_8259A( nIrqNum );

		for ( psAction = psFirst; NULL != psAction; psAction = psAction->psNext )
		{
			if ( psAction->pTopHandler != NULL )
			{
				int nRet = psAction->pTopHandler( nIrqNum, psAction->pData, psRegs );

				if ( ( nRet & IRQRET_RUN_BH ) && psAction->pBottomHandler != NULL )
				{
					queue_bottom_handler( psAction );
				}
				if ( nRet & IRQRET_SCHEDULE )
				{
					bNeedSchedule = true;
				}
				if ( nRet & IRQRET_BREAK )
				{
					break;
				}
			}
			else
			{
				if ( psAction->pBottomHandler != NULL )
				{
					queue_bottom_handler( psAction );
				}
			}
		}
		spinlock( &g_sIrqLock );
		g_anIrqRunning[nIrqNum]--;
		nIn = g_nBottomIn;
		spinunlock( &g_sIrqLock );
		/* The I/O APIC's pin needs no mask: until the EOI the local APIC
		   takes no more of this vector, nor the I/O APIC of a level pin.
		   Unlike the 8259s', a mask set by a handler stays. */
		if ( g_bIoApic )
			apic_eoi();
		else
			enable_8259A_irq( nIrqNum );

		for ( ;; )
		{
			spinlock( &g_sIrqLock );
			if ( g_nBottomOut == nIn )
			{
				spinunlock( &g_sIrqLock );
				break;
			}
			psAction = g_apsBottomQueue[( g_nBottomOut++ ) & ( BOTTOM_QUEUE_SIZE - 1 )];
			if ( psAction == NULL )
			{
				/* released since */
				spinunlock( &g_sIrqLock );
				continue;
			}
			psAction->nFlags &= ~IRQF_BH_IN_LIST;

			if ( ( psAction->nFlags & IRQF_BH_ACTIVE ) == 0 )
			{
				psAction->nFlags |= IRQF_BH_ACTIVE;
				spinunlock( &g_sIrqLock );

#ifdef SYLLABLE_DEBUG_CHECKS
				atomic_inc( &g_nDebugBottomHandlers );
#endif
				sti();
				psAction->pBottomHandler( psAction->nIrqNum, psAction->pData );
				cli();
#ifdef SYLLABLE_DEBUG_CHECKS
				atomic_dec( &g_nDebugBottomHandlers );
#endif

				spinlock( &g_sIrqLock );
				psAction->nFlags &= ~IRQF_BH_ACTIVE;
				spinunlock( &g_sIrqLock );
			}
			else
			{	// If the handler was active we re-insert it to the list, so the next IRQ can handle it
				psAction->nFlags |= IRQF_BH_IN_LIST;
				g_apsBottomQueue[( g_nBottomIn++ ) & ( BOTTOM_QUEUE_SIZE - 1 )] = psAction;
				spinunlock( &g_sIrqLock );
			}
		}
	}
	else
	{
		if ( nIrqNum == 1 )
		{
			int n;

			mask_and_ack_irq( nIrqNum );
			inb_p( 0x60 );
			n = inb_p( 0x61 );
			outb_p( n | 0x80, 0x61 );
			outb_p( n & ~0x80, 0x61 );
			mask_irq( nIrqNum, false );
		}
		else if ( nIrqNum == 13 )
		{
			// reset FPU busy latch
			mask_and_ack_irq( nIrqNum );
			outb( 0, 0xF0 );
			mask_irq( nIrqNum, false );
			printk( "IRQ13 received!\n" );
		}
		else if ( nIrqNum < 16 )
		{
			mask_and_ack_irq( nIrqNum );
			reflect_irq_to_realmode( psRegs, nIrqNum + ( ( nIrqNum < 8 ) ? 0x08 : 0x68 ) );
			mask_irq( nIrqNum, false );
		}
		else
		{
			/* The BIOS knows of no IRQ from 16 on */
			mask_and_ack_irq( nIrqNum );
		}
	}
	if ( psThread != NULL )
	{
		psThread->tr_nIrqDepth--;
	}
	if ( bNeedSchedule )
	{
		DoSchedule( psRegs );
	}
}

/* The handlers of the vectors for drivers. g_sIrqLock is for them too, but
 * any processor may take such an interrupt, several at once. */
static struct
{
	irq_top_handler *pHandler;	/* NULL when the vector is free */
	void *pData;
	int nRunning;			/* calls of the handler under way */
} g_asVectors[VECTOR_COUNT];

void handle_vector( SysCallRegs_s *psRegs, int nIndex )
{
	Thread_s *psThread = CURRENT_THREAD;
	irq_top_handler *pHandler;
	void *pData;
	int nRet = 0;

	if ( psThread != NULL )
	{
		psThread->tr_nIrqDepth++;
	}
	debug_delay_point();

	spinlock( &g_sIrqLock );
	pHandler = g_asVectors[nIndex].pHandler;
	pData = g_asVectors[nIndex].pData;
	if ( pHandler != NULL )
	{
		g_asVectors[nIndex].nRunning++;
	}
	spinunlock( &g_sIrqLock );

	if ( pHandler != NULL )
	{
		nRet = pHandler( INT_VECTOR0 + nIndex, pData, psRegs );

		spinlock( &g_sIrqLock );
		g_asVectors[nIndex].nRunning--;
		spinunlock( &g_sIrqLock );
	}
	apic_eoi();

	if ( psThread != NULL )
	{
		psThread->tr_nIrqDepth--;
	}
	if ( nRet & IRQRET_SCHEDULE )
	{
		DoSchedule( psRegs );
	}
}

//****************************************************************************/
/** Gives a driver an interrupt vector of its own, for a device that raises
 *  its interrupt at a processor's local APIC itself, without an IRQ.
 * \ingroup Interrupts
 * \param pHandler called with the vector and pData on the processor that
 *     took the interrupt, with interrupts off. Returns IRQRET_SCHEDULE for
 *     the scheduler to run at once, else 0.
 * \return the vector, which the driver tells its device, -ENODEV when the
 *     processors have no local APIC in use or -EBUSY when no vector is free.
 *****************************************************************************/
int request_vector( irq_top_handler *pHandler, void *pData )
{
	uint32 nFlags;
	int i;

	if ( g_bAPICPresent == false )
	{
		return ( -ENODEV );
	}
	nFlags = spinlock_disable( &g_sIrqLock );
	for ( i = 0; i < VECTOR_COUNT; i++ )
	{
		/* One whose handler still runs is not yet released */
		if ( g_asVectors[i].pHandler == NULL && g_asVectors[i].nRunning == 0 )
		{
			g_asVectors[i].pHandler = pHandler;
			g_asVectors[i].pData = pData;
			break;
		}
	}
	spinunlock_enable( &g_sIrqLock, nFlags );
	return ( i < VECTOR_COUNT ? INT_VECTOR0 + i : -EBUSY );
}

//****************************************************************************/
/** Gives back a vector from request_vector(). The device must no longer raise
 *  it. The handler is not running any more when this returns, so it may not
 *  be called from the handler.
 * \ingroup Interrupts
 *****************************************************************************/
void release_vector( int nVector )
{
	int nIndex = nVector - INT_VECTOR0;
	uint32 nFlags;
	bool bDone;

	kassertw( nIndex >= 0 && nIndex < VECTOR_COUNT );

	nFlags = spinlock_disable( &g_sIrqLock );
	g_asVectors[nIndex].pHandler = NULL;
	spinunlock_enable( &g_sIrqLock, nFlags );
	do
	{
		nFlags = spinlock_disable( &g_sIrqLock );
		bDone = g_asVectors[nIndex].nRunning == 0;
		spinunlock_enable( &g_sIrqLock, nFlags );
	} while ( bDone == false );
}

void init_irq_controller( void )
{
	/* Mask all interrupts */
	outb( 0xff, PIC_SLAVE_IMR );
	outb( 0xff, PIC_MASTER_IMR );
	
	/* Initialize the PIC */
	outb( 0x11, PIC_MASTER_CMD );
	outb( 0x20, PIC_MASTER_IMR ); // First PIC start at vector 0x20
	outb( 0x04, PIC_MASTER_IMR );
	outb( MASTER_ICW4_DEFAULT, PIC_MASTER_IMR );
	
	outb( 0x11, PIC_SLAVE_CMD );
	outb( 0x28, PIC_SLAVE_IMR ); // Second PIC start at vector 0x28
	outb( 0x02, PIC_SLAVE_IMR );
	outb( SLAVE_ICW4_DEFAULT, PIC_SLAVE_IMR );
	
	/* Mask all interrupts */
	outb( cached_A1, PIC_SLAVE_IMR );
	outb( cached_21, PIC_MASTER_IMR );
	
	/* Enable IRQ 0 (Timer), 2 (Connection to slave) and 6 (floppy) */
	enable_8259A_irq( 0 );
	enable_8259A_irq( 2 );
	enable_8259A_irq( 6 );
}

//****************************************************************************/
/** Moves the devices' interrupts from the 8259s to the I/O APIC, when bUse
 *  and ACPI names one (kernel/ioapic.c), as Linux does on a PC with ACPI:
 *  once, before interrupts are first enabled, after init_smp() has set up
 *  the boot processor's local APIC. The 8259s stay set up, all masked.
 *  The IRQs enabled so far stay so.
 * \ingroup Interrupts
 *****************************************************************************/
void init_irq_ioapic( bool bUse )
{
	uint32 nEnabled = ~cached_irq_mask & 0xffff & ~( 1 << PIC_CASCADE_IR );

	if ( bUse && g_bAPICPresent && init_ioapic( nEnabled ) )
	{
		/* The 8259s before LINT0: their output must fall while LINT0
		   still takes it, or the processor may keep an interrupt they
		   raised, with no vector. QEMU then gives vector -1 at the first
		   sti(), a general protection fault. */
		outb( 0xff, PIC_SLAVE_IMR );
		outb( 0xff, PIC_MASTER_IMR );
		apic_write( APIC_LVT0, APIC_DM_EXTINT | APIC_LVT_MASKED );
		g_bIoApic = true;
		printk( "Interrupts go through the I/O APIC\n" );
	}
	else
	{
		printk( "Interrupts go through the 8259s\n" );
	}
}










