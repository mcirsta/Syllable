/*
 * The xHCI driver's place in Syllable: it finds the controllers on the PCI
 * bus, maps their registers, takes their interrupt and starts them.
 *
 * It stands where NetBSD's sys/dev/pci/xhci_pci.c (revision 1.33) stood,
 * and follows its order of steps. Not taken over from it: MSI and MSI-X
 * (the controller's ordinary interrupt line is used), and the switching
 * of ports from EHCI to xHCI on Intel chipsets.
 */

/*
 * Copyright (c) 2013 Jonathan A. Kollasch
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED
 * TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
 * LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
 * NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/irq.h>
#include <kernel/device.h>
#include <kernel/string.h>
#include <kernel/signal.h>
#include <kernel/pci.h>

#include "xhcireg.h"
#include "xhcivar.h"

#define PCI_INTERFACE_XHCI	0x30

static PCI_bus_s *g_psPCIBus;

static int xhci_pci_interrupt( int nIrq, void *pData, SysCallRegs_s *psRegs )
{
	xhci_intr( pData );
	return ( 0 );
}

/* The size of the memory behind the first base address register */
static uint32 xhci_pci_register_size( const PCI_Info_s *psInfo )
{
	int nOffset = PCI_BASE_REGISTERS;
	uint32 nBase;
	uint32 nSize;

	nBase = g_psPCIBus->read_pci_config( psInfo->nBus, psInfo->nDevice, psInfo->nFunction, nOffset, 4 );
	g_psPCIBus->write_pci_config( psInfo->nBus, psInfo->nDevice, psInfo->nFunction, nOffset, 4, ~0 );
	nSize = g_psPCIBus->read_pci_config( psInfo->nBus, psInfo->nDevice, psInfo->nFunction, nOffset, 4 );
	g_psPCIBus->write_pci_config( psInfo->nBus, psInfo->nDevice, psInfo->nFunction, nOffset, 4, nBase );
	nSize &= PCI_ADDRESS_MEMORY_32_MASK;
	return ( nSize & ~( nSize - 1 ) );
}

static void xhci_pci_detach( struct xhci_softc *sc )
{
	if ( sc->sc_softintr != NULL )
	{
		xhci_bus_detach( sc );
		/* the controller is halted first, so that nothing schedules it again */
		xhci_detach( sc, 0 );
		release_irq( sc->sc_pci.u.h0.nInterruptLine, sc->sc_irq_handle );
		delete_deferred_work( sc->sc_softintr );
	}
	delete_area( sc->sc_area );
	kfree( sc );
}

/*
 * Intel chipsets that have EHCI as well start with their ports on EHCI.
 * The ports the firmware lets the system move are moved to xHCI, which
 * runs USB 2 devices too (NetBSD's xhci_pci_port_route()).
 */
static void xhci_pci_intel_route( PCI_Info_s *psInfo )
{
	uint32 nMask;

	nMask = g_psPCIBus->read_pci_config( psInfo->nBus, psInfo->nDevice, psInfo->nFunction, PCI_XHCI_INTEL_USB3PRM, 4 );
	g_psPCIBus->write_pci_config( psInfo->nBus, psInfo->nDevice, psInfo->nFunction, PCI_XHCI_INTEL_USB3_PSSEN, 4, nMask );
	nMask = g_psPCIBus->read_pci_config( psInfo->nBus, psInfo->nDevice, psInfo->nFunction, PCI_XHCI_INTEL_USB2PRM, 4 );
	g_psPCIBus->write_pci_config( psInfo->nBus, psInfo->nDevice, psInfo->nFunction, PCI_XHCI_INTEL_XUSB2PR, 4, nMask );
}

static status_t xhci_pci_attach( int nDeviceID, PCI_Info_s *psInfo )
{
	struct xhci_softc *sc;
	uint32 nCommand;
	uint32 nPhys;
	uint32 nSize;
	void *pBase = NULL;

	if ( psInfo->u.h0.nInterruptLine == 0 || psInfo->u.h0.nInterruptLine == 0xff )
	{
		printk( "usb_xhci: controller %d:%d.%d has no interrupt line\n", psInfo->nBus, psInfo->nDevice, psInfo->nFunction );
		return ( -ENODEV );
	}
	if ( ( psInfo->u.h0.nBase0 & PCI_ADDRESS_SPACE ) != 0 )
	{
		printk( "usb_xhci: the registers of %d:%d.%d are not in memory\n", psInfo->nBus, psInfo->nDevice, psInfo->nFunction );
		return ( -ENODEV );
	}
	if ( ( psInfo->u.h0.nBase0 & PCI_ADDRESS_TYPE ) == PCI_ADDRESS_TYPE_64 && psInfo->u.h0.nBase1 != 0 )
	{
		printk( "usb_xhci: the registers of %d:%d.%d are above 4 GB\n", psInfo->nBus, psInfo->nDevice, psInfo->nFunction );
		return ( -ENODEV );
	}

	/* Memory and bus master on, in case the BIOS left them off */
	nCommand = g_psPCIBus->read_pci_config( psInfo->nBus, psInfo->nDevice, psInfo->nFunction, PCI_COMMAND, 2 );
	g_psPCIBus->write_pci_config( psInfo->nBus, psInfo->nDevice, psInfo->nFunction, PCI_COMMAND, 2,
		nCommand | PCI_COMMAND_MEMORY | PCI_COMMAND_MASTER );

	sc = kmalloc( sizeof( *sc ), MEMF_KERNEL | MEMF_CLEAR );
	if ( sc == NULL )
	{
		return ( -ENOMEM );
	}
	sc->sc_pci = *psInfo;

	/* Map the registers */
	nPhys = psInfo->u.h0.nBase0 & PCI_ADDRESS_MEMORY_32_MASK;
	nSize = PAGE_ALIGN( xhci_pci_register_size( psInfo ) + ( nPhys & ~PAGE_MASK ) );
	sc->sc_area = create_area( "usb_xhci_registers", &pBase, nSize, nSize, AREA_ANY_ADDRESS | AREA_KERNEL, AREA_FULL_LOCK );
	if ( sc->sc_area < 0 )
	{
		kfree( sc );
		return ( -ENOMEM );
	}
	remap_area( sc->sc_area, ( void * )( nPhys & PAGE_MASK ) );
	sc->sc_ioh = ( uint8 * )pBase + ( nPhys & ~PAGE_MASK );
	sc->sc_ios = nSize;

	/*
	 * The controller is set up but not started before its interrupt is
	 * taken: the line may be shared, and the handler reads the
	 * controller's registers.
	 *
	 * The registers are read and written 32 bits at a time only, as
	 * the xHCI specification lays them out: QEMU's controller answers
	 * a narrower read of some of them with 0.
	 */
	sc->sc_quirks = XHCI_DEFERRED_START | XHCI_32BIT_ACCESS;
	if ( xhci_init( sc ) != 0 )
	{
		printk( "usb_xhci: controller %d:%d.%d could not be set up\n", psInfo->nBus, psInfo->nDevice, psInfo->nFunction );
		delete_area( sc->sc_area );
		kfree( sc );
		return ( -EIO );
	}
	if ( psInfo->nVendorID == 0x8086 )
		xhci_pci_intel_route( psInfo );

	sc->sc_softintr = create_deferred_work( xhci_softintr, sc );
	sc->sc_irq_handle = request_irq( psInfo->u.h0.nInterruptLine, xhci_pci_interrupt, NULL, SA_SHIRQ, "usb_xhci", sc );
	if ( sc->sc_softintr == NULL || sc->sc_irq_handle < 0 )
	{
		printk( "usb_xhci: no interrupt %d for controller %d:%d.%d\n", psInfo->u.h0.nInterruptLine, psInfo->nBus, psInfo->nDevice, psInfo->nFunction );
		if ( sc->sc_softintr != NULL )
		{
			delete_deferred_work( sc->sc_softintr );
			sc->sc_softintr = NULL;
		}
		xhci_detach( sc, 0 );
		delete_area( sc->sc_area );
		kfree( sc );
		return ( -EBUSY );
	}
	xhci_start( sc );

	if ( xhci_noop_command( sc ) != 0 )
	{
		printk( "usb_xhci: controller %d:%d.%d does not answer a command\n", psInfo->nBus, psInfo->nDevice, psInfo->nFunction );
		xhci_pci_detach( sc );
		return ( -EIO );
	}

	if ( xhci_bus_attach( sc ) != 0 )
	{
		printk( "usb_xhci: controller %d:%d.%d not added to the USB stack\n", psInfo->nBus, psInfo->nDevice, psInfo->nFunction );
		xhci_pci_detach( sc );
		return ( -EIO );
	}

	if ( claim_device( nDeviceID, psInfo->nHandle, "USB 3 xHCI controller", DEVICE_CONTROLLER ) != 0 )
	{
		xhci_pci_detach( sc );
		return ( -EBUSY );
	}
	set_device_data( psInfo->nHandle, sc );
	printk( "usb_xhci: controller %d:%d.%d, interrupt %d, %d ports, %d device slots\n", psInfo->nBus, psInfo->nDevice, psInfo->nFunction,
		psInfo->u.h0.nInterruptLine, sc->sc_maxports, sc->sc_maxslots );
	return ( 0 );
}

status_t device_init( int nDeviceID )
{
	PCI_Info_s sInfo;
	bool bFound = false;
	int i;

	g_psPCIBus = get_busmanager( PCI_BUS_NAME, PCI_BUS_VERSION );
	if ( g_psPCIBus == NULL )
	{
		return ( -1 );
	}
	g_psBus = get_busmanager( USB_BUS_NAME, USB_BUS_VERSION );
	if ( g_psBus == NULL )
	{
		return ( -1 );
	}
	for ( i = 0; g_psPCIBus->get_pci_info( &sInfo, i ) == 0; i++ )
	{
		if ( sInfo.nClassBase == PCI_SERIAL_BUS && sInfo.nClassSub == PCI_USB && sInfo.nClassApi == PCI_INTERFACE_XHCI )
		{
			if ( xhci_pci_attach( nDeviceID, &sInfo ) == 0 )
			{
				bFound = true;
			}
		}
	}
	return ( bFound ? 0 : -1 );
}

/* The kernel calls this for every claimed controller before
   device_uninit(). */
void device_release( int nDeviceID, int nDeviceHandle, void *pPrivateData )
{
	xhci_pci_detach( pPrivateData );
	release_device( nDeviceHandle );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
