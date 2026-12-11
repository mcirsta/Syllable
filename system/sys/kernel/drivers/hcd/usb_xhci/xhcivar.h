/*	$NetBSD: xhcivar.h,v 1.26 2025/08/02 22:53:47 mlelstv Exp $	*/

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
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED
 * TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT HOLDER OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS;
 * OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR
 * OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF
 * ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#ifndef _DEV_USB_XHCIVAR_H_
#define _DEV_USB_XHCIVAR_H_

#include <kernel/bsd_compat.h>
#include <kernel/string.h>
#include <kernel/spinlock.h>
#include <kernel/dma_map.h>
#include <kernel/deferred.h>
#include <kernel/pci.h>
#include <kernel/usb.h>
#include <atheos/time.h>

/* The driver's own results. The names are NetBSD's. */
typedef enum {
	USBD_NORMAL_COMPLETION = 0,
	USBD_IN_PROGRESS,
	USBD_INVAL,
	USBD_NOMEM,
	USBD_CANCELLED,
	USBD_IOERROR,
	USBD_STALLED,
	USBD_TIMEOUT,
	USBD_NO_ADDR
} usbd_status;

#define USBD_DEFAULT_TIMEOUT	5000	/* ms */

#define USB_UFRAMES_PER_FRAME	8

#define usb_delay_ms(bus, ms)	snooze((ms) * 1000)

/*
 * Memory that the controller and the driver share. It comes cleared.
 * usb_syncmem() does nothing on a PC; where memory has to be handed over
 * to the device, it will be sync_dma_map().
 */
typedef struct {
	void *udma_addr;
	uint64_t udma_phys;
	size_t udma_size;
} usb_dma_t;

#define KERNADDR(dma, o)	((void *)((char *)(dma)->udma_addr + (o)))
#define DMAADDR(dma, o)		((dma)->udma_phys + (o))
#define usb_allocmem(tag, size, align, flags, dma) \
				xhci_allocmem((size), (align), (dma))
#define usb_syncmem(dma, o, len, ops)	do { } while (0)

static inline int
xhci_allocmem(size_t size, size_t align, usb_dma_t *dma)
{
	dma->udma_addr = alloc_dma_memory(NULL, size, align, &dma->udma_phys);
	if (dma->udma_addr == NULL)
		return ENOMEM;
	memset(dma->udma_addr, 0, size);
	dma->udma_size = size;
	return 0;
}

static inline void
usb_freemem(usb_dma_t *dma)
{
	if (dma->udma_addr != NULL)
		free_dma_memory(dma->udma_addr, dma->udma_size);
	dma->udma_addr = NULL;
}

#define XHCI_MAX_DCI	31

struct xhci_soft_trb {
	uint64_t trb_0;
	uint32_t trb_2;
	uint32_t trb_3;
};

#ifdef notyet
struct xhci_xfer {
	struct usbd_xfer xx_xfer;
	struct xhci_soft_trb *xx_trb;
	u_int xx_ntrb;
	u_int xx_isoc_done;
};
#endif /* notyet */

struct xhci_ring {
	usb_dma_t xr_dma;
	kmutex_t xr_lock;
	struct xhci_trb * xr_trb;
	void **xr_cookies;
	u_int xr_ntrb;			/* number of elements for above */
	u_int xr_ep;			/* enqueue pointer */
	u_int xr_cs;			/* cycle state */
	bool is_halted;
};

struct xhci_slot {
	usb_dma_t xs_dc_dma;		/* device context page */
	usb_dma_t xs_ic_dma;		/* input context page */
	struct xhci_ring *xs_xr[XHCI_MAX_DCI + 1];
					/* transfer rings */
	u_int xs_idx;			/* slot index */
	u_int xs_ep0_mps;		/* control endpoint's packet size */
};

struct xhci_softc {
	/* Syllable's side */
	PCI_Info_s sc_pci;
	int sc_irq_handle;
	area_id sc_area;		/* the registers */
	DeferredWork_s *sc_softintr;	/* reads the event ring */
	USB_bus_driver_s *sc_usbbus;	/* the bus as Syllable's stack sees it */
	USB_packet_s *sc_rh_packet;	/* root hub's status change packet */
	uint32_t sc_rh_changed;		/* ports changed, bit n for port n */
	int sc_rhports;			/* ports shown on the root hub */

	bus_size_t sc_ios;
	bus_space_tag_t sc_iot;
	bus_space_handle_t sc_ioh;	/* Base */
	bus_space_handle_t sc_cbh;	/* Capability Base */
	bus_space_handle_t sc_obh;	/* Operational Base */
	bus_space_handle_t sc_rbh;	/* Runtime Base */
	bus_space_handle_t sc_dbh;	/* Doorbell Registers */
	kmutex_t sc_rhlock;
	kmutex_t sc_lock;
	SpinLock_s sc_intr_lock;

	bus_size_t sc_pgsz;		/* xHCI page size */
	uint32_t sc_ctxsz;
	int sc_maxslots;
	int sc_maxintrs;
	int sc_maxspbuf;
	int sc_isthresh;		/* value in frames */

	/*
	 * Port routing and root hub - xHCI 4.19.7
	 */
	int sc_maxports;		/* number of controller ports */
	int sc_usb3nports;
	int sc_usb2nports;

	uint8_t *sc_ctlrportbus;	/* a bus bit per port */

	int *sc_ctlrportmap;
	int *sc_rhportmap[2];
	int sc_rhportcount[2];
	struct xhci_slot * sc_slots;

	struct xhci_ring *sc_cr;	/* command ring */
	struct xhci_ring *sc_er;	/* event ring */

	usb_dma_t sc_eventst_dma;
	usb_dma_t sc_dcbaa_dma;
	usb_dma_t sc_spbufarray_dma;
	usb_dma_t *sc_spbuf_dma;

	kcondvar_t sc_cmdbusy_cv;
	kcondvar_t sc_command_cv;
	bus_addr_t sc_command_addr;
	struct xhci_soft_trb sc_result_trb;
	bool sc_resultpending;

	bool sc_dying;

	void (*sc_vendor_init)(struct xhci_softc *);
	int (*sc_vendor_port_status)(struct xhci_softc *, uint32_t, int);

	int sc_quirks;
#define XHCI_QUIRK_INTEL	__BIT(0) /* Intel xhci chip */
#define XHCI_DEFERRED_START	__BIT(1)
#define XHCI_32BIT_ACCESS	__BIT(2)
	uint32_t sc_hcc;		/* copy of HCCPARAMS1 */
	uint32_t sc_hcc2;		/* copy of HCCPARAMS2 */

};

int	xhci_init(struct xhci_softc *);
void	xhci_start(struct xhci_softc *);
int	xhci_intr(void *);
void	xhci_softintr(void *);
int	xhci_detach(struct xhci_softc *, int);
int	xhci_noop_command(struct xhci_softc * const);
int xhci_bus_attach(struct xhci_softc * const);
void xhci_bus_detach(struct xhci_softc * const);

extern USB_bus_s *g_psBus;

#define XHCI_TRANSFER_RING_TRBS 256

#endif /* _DEV_USB_XHCIVAR_H_ */
