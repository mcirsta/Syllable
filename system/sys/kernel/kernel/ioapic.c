/*
 *  The Syllable kernel
 *  The I/O APIC, which takes the devices' interrupts to the local APICs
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

/* ACPI's MADT names the I/O APICs and the global system interrupts (GSIs)
 * each takes, from its first. An IRQ number of ours is the ISA interrupt
 * of that number below 16, on the GSI of that number unless the MADT moves
 * it (an interrupt source override: the PIT's IRQ 0 is usually GSI 2), and
 * the GSI of that number from 16. Every IRQ goes to the boot processor, at
 * vector INT_IRQ0 + its number, as from the 8259s; irq.c does the rest. */

#include <kernel/types.h>
#include <kernel/irq.h>
#include <kernel/areas.h>
#include <kernel/malloc.h>
#include <kernel/spinlock.h>
#include <kernel/kdebug.h>
#include <kernel/string.h>
#include <posix/errno.h>

#include <inc/acpi.h>
#include <inc/apic.h>
#include <inc/smp.h>
#include <inc/ioapic.h>

/* Two registers: one selects, the other reads or writes what it selected */
#define IOAPIC_SELECT		0
#define IOAPIC_WINDOW		4	/* 0x10 bytes on */
#define IOAPIC_VERSION		0x01
#define IOAPIC_REDIRECT( n )	( 0x10 + 2 * ( n ) )

/* The low half of a redirection entry: the vector, delivered as it is
 * (fixed) to a processor named by its APIC ID in the top byte of the high
 * half; and these */
#define IOAPIC_ACTIVE_LOW	( 1 << 13 )
#define IOAPIC_LEVEL		( 1 << 15 )
#define IOAPIC_MASKED		( 1 << 16 )

#define MAX_IOAPICS		8

typedef struct
{
	vuint32 *pnRegs;
	int nGsiBase;
	int nPins;
} IoApic_s;

typedef struct
{
	int8 nApic;		/* in g_asIoApics; -1 when the IRQ has no pin */
	uint8 nPin;
	uint8 nMode;		/* IRQ_MODE_* */
	bool bMasked;
	int nGsi;
} IrqPin_s;

static IoApic_s g_asIoApics[MAX_IOAPICS];
static int g_nIoApicCount = 0;
static IrqPin_s g_asIrqPins[IRQ_COUNT];

/* For the redirection entries: any processor may mask or unmask an IRQ.
 * Taken with interrupts off. */
static SPIN_LOCK( g_sIoApicLock, "ioapic_lock" );

static uint32 ioapic_read( IoApic_s *psApic, uint32 nReg )
{
	psApic->pnRegs[IOAPIC_SELECT] = nReg;
	return ( psApic->pnRegs[IOAPIC_WINDOW] );
}

static void ioapic_write( IoApic_s *psApic, uint32 nReg, uint32 nValue )
{
	psApic->pnRegs[IOAPIC_SELECT] = nReg;
	psApic->pnRegs[IOAPIC_WINDOW] = nValue;
}

/* Writes the redirection entry of an IRQ's pin, g_sIoApicLock held */
static void ioapic_write_entry( int nIrqNum )
{
	IrqPin_s *psPin = &g_asIrqPins[nIrqNum];
	IoApic_s *psApic = &g_asIoApics[psPin->nApic];
	uint32 nLow = INT_IRQ0 + nIrqNum;

	if ( psPin->nMode & IRQ_MODE_ACTIVE_LOW )
		nLow |= IOAPIC_ACTIVE_LOW;
	if ( psPin->nMode & IRQ_MODE_LEVEL )
		nLow |= IOAPIC_LEVEL;
	if ( psPin->bMasked )
		nLow |= IOAPIC_MASKED;

	/* The high half first: the low one may unmask the pin */
	ioapic_write( psApic, IOAPIC_REDIRECT( psPin->nPin ) + 1, ( uint32 )g_nBootCPU << 24 );
	ioapic_write( psApic, IOAPIC_REDIRECT( psPin->nPin ), nLow );
}

static void add_ioapic( int nId, uint32 nAddress, int nGsiBase )
{
	IoApic_s *psApic;
	void *pRegs = NULL;
	area_id hArea;

	if ( g_nIoApicCount == MAX_IOAPICS )
	{
		printk( "I/O APIC %d left out: only %d are used\n", nId, MAX_IOAPICS );
		return;
	}
	hArea = create_area( "ioapic_registers", &pRegs, PAGE_SIZE, PAGE_SIZE, AREA_ANY_ADDRESS | AREA_KERNEL, AREA_FULL_LOCK );
	if ( hArea < 0 )
		return;
	if ( remap_area( hArea, ( void * )( nAddress & PAGE_MASK ) ) < 0 )
	{
		delete_area( hArea );
		return;
	}
	psApic = &g_asIoApics[g_nIoApicCount++];
	psApic->pnRegs = ( vuint32 * )( ( uint32 )pRegs + ( nAddress & ~PAGE_MASK ) );
	psApic->nGsiBase = nGsiBase;
	psApic->nPins = ( ( ioapic_read( psApic, IOAPIC_VERSION ) >> 16 ) & 0xff ) + 1;
	printk( "I/O APIC %d at 0x%08x: global interrupts %d to %d\n", nId, ( uint )nAddress, nGsiBase, nGsiBase + psApic->nPins - 1 );
}

/* An interrupt source override: the ISA IRQ nSource is on nGsi, with the
 * polarity and trigger in nFlags (MPS INTI flags; 0 is the bus's own) */
static void apply_override( int nSource, int nGsi, uint16 nFlags, int *pnGsi, uint8 *pnMode )
{
	int nPolarity = nFlags & 3;
	int nTrigger = ( nFlags >> 2 ) & 3;

	pnGsi[nSource] = nGsi;
	if ( nPolarity == 1 )
		pnMode[nSource] &= ~IRQ_MODE_ACTIVE_LOW;
	else if ( nPolarity == 3 )
		pnMode[nSource] |= IRQ_MODE_ACTIVE_LOW;
	if ( nTrigger == 1 )
		pnMode[nSource] &= ~IRQ_MODE_LEVEL;
	else if ( nTrigger == 3 )
		pnMode[nSource] |= IRQ_MODE_LEVEL;
	printk( "IRQ %d is global interrupt %d, %s, active when %s\n", nSource, nGsi,
		( pnMode[nSource] & IRQ_MODE_LEVEL ) ? "level" : "edge",
		( pnMode[nSource] & IRQ_MODE_ACTIVE_LOW ) ? "low" : "high" );
}

//****************************************************************************/
/** Moves the devices' interrupts to the I/O APICs that ACPI's MADT names,
 *  all to the boot processor. Called once, before interrupts are first
 *  enabled, after the boot processor's local APIC is set up; when it
 *  returns true, irq.c masks the 8259s and LINT0, where theirs come in.
 * \param nEnabled	A bit for each IRQ below 16 to leave unmasked
 * \return true when there is an I/O APIC and it now takes the interrupts
 * \ingroup Interrupts
 *****************************************************************************/
bool init_ioapic( uint32 nEnabled )
{
	AcpiTableHeader_s sHeader;
	uint8 anFadt[ACPI_FADT_SCI_INT + 2];
	int anGsi[IRQ_COUNT];
	uint8 anMode[IRQ_COUNT];
	bool abOverridden[16];
	uint8 *pTable;
	uint32 nOffset;
	uint32 nFlags;
	int nLength;
	int i, j;

	nLength = acpi_read_table( ACPI_MADT_SIGNATURE, &sHeader, sizeof( sHeader ) );
	if ( nLength < ( int )sizeof( AcpiMadt_s ) )
		return ( false );
	pTable = kmalloc( nLength, MEMF_KERNEL | MEMF_OKTOFAIL );
	if ( pTable == NULL )
		return ( false );
	acpi_read_table( ACPI_MADT_SIGNATURE, pTable, nLength );

	/* ISA's interrupts are edge-triggered and active when high, PCI's level-
	   triggered and active when low; so is the SCI, unless the MADT says
	   otherwise (ACPI 5.2.12.5) */
	for ( i = 0; i < IRQ_COUNT; i++ )
	{
		anGsi[i] = i;
		anMode[i] = ( i < 16 ) ? 0 : ( IRQ_MODE_LEVEL | IRQ_MODE_ACTIVE_LOW );
	}
	if ( acpi_read_table( ACPI_FADT_SIGNATURE, anFadt, sizeof( anFadt ) ) >= ( int )sizeof( anFadt ) )
	{
		int nSci = anFadt[ACPI_FADT_SCI_INT] | ( anFadt[ACPI_FADT_SCI_INT + 1] << 8 );

		if ( nSci < IRQ_COUNT )
			anMode[nSci] = IRQ_MODE_LEVEL | IRQ_MODE_ACTIVE_LOW;
	}
	memset( abOverridden, 0, sizeof( abOverridden ) );

	for ( nOffset = sizeof( AcpiMadt_s ); nOffset + sizeof( AcpiMadtEntry_s ) <= ( uint32 )nLength; )
	{
		AcpiMadtEntry_s *psEntry = ( AcpiMadtEntry_s * )( pTable + nOffset );

		if ( psEntry->ame_nLength < sizeof( AcpiMadtEntry_s ) || nOffset + psEntry->ame_nLength > ( uint32 )nLength )
			break;
		if ( psEntry->ame_nType == ACPI_MADT_IOAPIC && psEntry->ame_nLength >= sizeof( AcpiMadtIoApic_s ) )
		{
			AcpiMadtIoApic_s *psIoApic = ( AcpiMadtIoApic_s * )psEntry;

			add_ioapic( psIoApic->ami_nId, psIoApic->ami_nAddr, psIoApic->ami_nGsiBase );
		}
		else if ( psEntry->ame_nType == ACPI_MADT_ISO && psEntry->ame_nLength >= sizeof( AcpiMadtIso_s ) )
		{
			AcpiMadtIso_s *psIso = ( AcpiMadtIso_s * )psEntry;

			if ( psIso->ais_nBus == 0 && psIso->ais_nSource < 16 )
			{
				apply_override( psIso->ais_nSource, psIso->ais_nGsi, psIso->ais_nFlags, anGsi, anMode );
				abOverridden[psIso->ais_nSource] = true;
			}
		}
		nOffset += psEntry->ame_nLength;
	}
	kfree( pTable );

	if ( g_nIoApicCount == 0 )
		return ( false );

	/* An IRQ whose GSI an override gave to another has no pin of its own,
	   as IRQ 2, the 8259s' cascade, when IRQ 0 is moved to GSI 2 */
	for ( i = 0; i < IRQ_COUNT; i++ )
	{
		if ( i < 16 && abOverridden[i] )
			continue;
		for ( j = 0; j < 16; j++ )
		{
			if ( abOverridden[j] && j != i && anGsi[j] == anGsi[i] )
				anGsi[i] = -1;
		}
	}

	for ( i = 0; i < IRQ_COUNT; i++ )
	{
		IrqPin_s *psPin = &g_asIrqPins[i];

		psPin->nApic = -1;
		psPin->nGsi = anGsi[i];
		psPin->nMode = anMode[i];
		psPin->bMasked = ( i >= 16 || ( nEnabled & ( 1 << i ) ) == 0 );
		for ( j = 0; anGsi[i] >= 0 && j < g_nIoApicCount; j++ )
		{
			IoApic_s *psApic = &g_asIoApics[j];

			if ( anGsi[i] >= psApic->nGsiBase && anGsi[i] < psApic->nGsiBase + psApic->nPins )
			{
				psPin->nApic = j;
				psPin->nPin = anGsi[i] - psApic->nGsiBase;
				break;
			}
		}
	}

	spinlock_cli( &g_sIoApicLock, nFlags );
	/* What the firmware left must not come in */
	for ( j = 0; j < g_nIoApicCount; j++ )
	{
		for ( i = 0; i < g_asIoApics[j].nPins; i++ )
			ioapic_write( &g_asIoApics[j], IOAPIC_REDIRECT( i ), IOAPIC_MASKED );
	}
	for ( i = 0; i < IRQ_COUNT; i++ )
	{
		if ( g_asIrqPins[i].nApic >= 0 )
			ioapic_write_entry( i );
	}
	spinunlock_restore( &g_sIoApicLock, nFlags );

	return ( true );
}

//****************************************************************************/
/** Whether an IRQ has a pin on an I/O APIC.
 * \ingroup Interrupts
 *****************************************************************************/
bool ioapic_has_pin( int nIrqNum )
{
	return ( nIrqNum >= 0 && nIrqNum < IRQ_COUNT && g_asIrqPins[nIrqNum].nApic >= 0 );
}

//****************************************************************************/
/** Masks or unmasks the pin of an IRQ; nothing when it has none.
 * \ingroup Interrupts
 *****************************************************************************/
void ioapic_mask_irq( int nIrqNum, bool bMask )
{
	uint32 nFlags;

	if ( ioapic_has_pin( nIrqNum ) == false )
		return;
	spinlock_cli( &g_sIoApicLock, nFlags );
	g_asIrqPins[nIrqNum].bMasked = bMask;
	ioapic_write_entry( nIrqNum );
	spinunlock_restore( &g_sIoApicLock, nFlags );
}

//****************************************************************************/
/** Sets how the line of an IRQ signals (IRQ_MODE_*).
 * \return 0, or -EINVAL when the IRQ has no pin
 * \ingroup Interrupts
 *****************************************************************************/
int ioapic_set_mode( int nIrqNum, uint32 nMode )
{
	IrqPin_s *psPin;
	uint32 nFlags;
	bool bMasked;

	if ( ioapic_has_pin( nIrqNum ) == false )
		return ( -EINVAL );
	psPin = &g_asIrqPins[nIrqNum];
	spinlock_cli( &g_sIoApicLock, nFlags );
	/* The trigger mode of an unmasked pin is not to be changed */
	bMasked = psPin->bMasked;
	psPin->bMasked = true;
	ioapic_write_entry( nIrqNum );
	psPin->nMode = nMode;
	psPin->bMasked = bMasked;
	ioapic_write_entry( nIrqNum );
	spinunlock_restore( &g_sIoApicLock, nFlags );
	return ( 0 );
}

//****************************************************************************/
/** The IRQ of a global system interrupt.
 * \return The IRQ, or -EINVAL when no IRQ has that GSI
 * \ingroup Interrupts
 *****************************************************************************/
int ioapic_gsi_to_irq( int nGsi )
{
	int i;

	for ( i = 0; i < IRQ_COUNT; i++ )
	{
		if ( g_asIrqPins[i].nApic >= 0 && g_asIrqPins[i].nGsi == nGsi )
			return ( i );
	}
	return ( -EINVAL );
}
