/*	$NetBSD: xhci.c,v 1.193 2026/06/17 09:57:24 msaitoh Exp $	*/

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

/*
 * USB rev 2.0 and rev 3.1 specification
 *  http://www.usb.org/developers/docs/
 * xHCI rev 1.1 specification
 *  http://www.intel.com/technology/usb/spec.htm
 */

/*
 * Adapted for Syllable. The side that faces the controller is NetBSD's;
 * the side that faces the USB stack is written for Syllable's. Suspend
 * and resume, isochronous transfers, polling and the tracing are cut.
 */

#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/irq.h>
#include <kernel/device.h>
#include <kernel/string.h>
#include <kernel/bsd_compat.h>

#include "xhcireg.h"
#include "xhcivar.h"

/* NetBSD's tracing: not here */
#define HEXDUMP(a, b, c)
#define DPRINTF(FMT,A,B,C,D)		do { } while (0)
#define DPRINTFN(N,FMT,A,B,C,D)		do { } while (0)
#define XHCIHIST_FUNC()
#define XHCIHIST_CALLED(name)
#define XHCIHIST_CALLARGS(FMT,A,B,C,D)

#define XHCI_DCI_SLOT 0
#define XHCI_DCI_EP_CONTROL 1

#define XHCI_ICI_INPUT_CONTROL 0

#define XHCI_COMMAND_RING_TRBS 256
#define XHCI_EVENT_RING_TRBS 256
#define XHCI_EVENT_RING_SEGMENTS 1
#define XHCI_TRB_3_ED_BIT XHCI_TRB_3_ISP_BIT

static int xhci_intr1(struct xhci_softc * const);
static void xhci_host_dequeue(struct xhci_ring * const);
static usbd_status xhci_do_command(struct xhci_softc * const,
    struct xhci_soft_trb * const, int);
static usbd_status xhci_do_command_locked(struct xhci_softc * const,
    struct xhci_soft_trb * const, int);
static usbd_status xhci_ring_init(struct xhci_softc * const,
    struct xhci_ring **, size_t, size_t);
static void xhci_ring_free(struct xhci_softc * const,
    struct xhci_ring ** const);

static inline uint32_t
xhci_read_1(const struct xhci_softc * const sc, bus_size_t offset)
{
	if (ISSET(sc->sc_quirks, XHCI_32BIT_ACCESS)) {
		uint32_t val;
		val = bus_space_read_4(sc->sc_iot, sc->sc_ioh, offset & ~3);
		return (val >> ((offset & 3) * NBBY)) & 0xff;
	} else {
		return bus_space_read_1(sc->sc_iot, sc->sc_ioh, offset);
	}
}

static inline uint32_t
xhci_read_2(const struct xhci_softc * const sc, bus_size_t offset)
{
	if (ISSET(sc->sc_quirks, XHCI_32BIT_ACCESS)) {
		uint32_t val;
		val = bus_space_read_4(sc->sc_iot, sc->sc_ioh, offset & ~3);
		return (val >> ((offset & 3) * NBBY)) & 0xffff;
	} else {
		return bus_space_read_2(sc->sc_iot, sc->sc_ioh, offset);
	}
}

static inline uint32_t
xhci_read_4(const struct xhci_softc * const sc, bus_size_t offset)
{
	return bus_space_read_4(sc->sc_iot, sc->sc_ioh, offset);
}

static inline void
xhci_write_1(const struct xhci_softc * const sc, bus_size_t offset,
    uint32_t value)
{
	if (ISSET(sc->sc_quirks, XHCI_32BIT_ACCESS)) {
		const uint32_t mask = 0xffU << ((offset & 3) * NBBY);
		uint32_t val;
		val = bus_space_read_4(sc->sc_iot, sc->sc_ioh, offset & ~3);
		val &= ~mask;
		val |= __SHIFTIN(value, mask);
		bus_space_write_4(sc->sc_iot, sc->sc_ioh, offset & ~3, val);
	} else {
		bus_space_write_1(sc->sc_iot, sc->sc_ioh, offset, value);
	}
}

#if 0 /* unused */
static inline void
xhci_write_4(const struct xhci_softc * const sc, bus_size_t offset,
    uint32_t value)
{
	bus_space_write_4(sc->sc_iot, sc->sc_ioh, offset, value);
}
#endif /* unused */

static inline uint32_t
xhci_cap_read_4(const struct xhci_softc * const sc, bus_size_t offset)
{
	return bus_space_read_4(sc->sc_iot, sc->sc_cbh, offset);
}

static inline uint32_t
xhci_op_read_4(const struct xhci_softc * const sc, bus_size_t offset)
{
	return bus_space_read_4(sc->sc_iot, sc->sc_obh, offset);
}

static inline void
xhci_op_write_4(const struct xhci_softc * const sc, bus_size_t offset,
    uint32_t value)
{
	bus_space_write_4(sc->sc_iot, sc->sc_obh, offset, value);
}

static inline uint64_t
xhci_op_read_8(const struct xhci_softc * const sc, bus_size_t offset)
{
	uint64_t value;

#ifdef XHCI_USE_BUS_SPACE_8
	value = bus_space_read_8(sc->sc_iot, sc->sc_obh, offset);
#else
	value = bus_space_read_4(sc->sc_iot, sc->sc_obh, offset);
	value |= (uint64_t)bus_space_read_4(sc->sc_iot, sc->sc_obh,
	    offset + 4) << 32;
#endif

	return value;
}

static inline void
xhci_op_write_8(const struct xhci_softc * const sc, bus_size_t offset,
    uint64_t value)
{
#ifdef XHCI_USE_BUS_SPACE_8
	bus_space_write_8(sc->sc_iot, sc->sc_obh, offset, value);
#else
	bus_space_write_4(sc->sc_iot, sc->sc_obh, offset + 0,
	    (value >> 0) & 0xffffffff);
	bus_space_write_4(sc->sc_iot, sc->sc_obh, offset + 4,
	    (value >> 32) & 0xffffffff);
#endif
}

static inline uint32_t
xhci_rt_read_4(const struct xhci_softc * const sc, bus_size_t offset)
{
	return bus_space_read_4(sc->sc_iot, sc->sc_rbh, offset);
}

static inline void
xhci_rt_write_4(const struct xhci_softc * const sc, bus_size_t offset,
    uint32_t value)
{
	bus_space_write_4(sc->sc_iot, sc->sc_rbh, offset, value);
}

static inline uint64_t
xhci_rt_read_8(const struct xhci_softc * const sc, bus_size_t offset)
{
	uint64_t value;

#ifdef XHCI_USE_BUS_SPACE_8
	value = bus_space_read_8(sc->sc_iot, sc->sc_rbh, offset);
#else
	value = bus_space_read_4(sc->sc_iot, sc->sc_rbh, offset);
	value |= (uint64_t)bus_space_read_4(sc->sc_iot, sc->sc_rbh,
	    offset + 4) << 32;
#endif

	return value;
}

static inline void
xhci_rt_write_8(const struct xhci_softc * const sc, bus_size_t offset,
    uint64_t value)
{
#ifdef XHCI_USE_BUS_SPACE_8
	bus_space_write_8(sc->sc_iot, sc->sc_rbh, offset, value);
#else
	bus_space_write_4(sc->sc_iot, sc->sc_rbh, offset + 0,
	    (value >> 0) & 0xffffffff);
	bus_space_write_4(sc->sc_iot, sc->sc_rbh, offset + 4,
	    (value >> 32) & 0xffffffff);
#endif
}

static inline void
xhci_db_write_4(const struct xhci_softc * const sc, bus_size_t offset,
    uint32_t value)
{
	bus_space_write_4(sc->sc_iot, sc->sc_dbh, offset, value);
}

static inline u_int
xhci_dci_to_ici(const u_int i)
{
	return i + 1;
}

static inline void *
xhci_slot_get_icv(struct xhci_softc * const sc, struct xhci_slot * const xs,
    const u_int ici)
{
	return KERNADDR(&xs->xs_ic_dma, sc->sc_ctxsz * ici);
}

static inline bus_addr_t
xhci_slot_get_icp(struct xhci_softc * const sc, struct xhci_slot * const xs,
    const u_int ici)
{
	return DMAADDR(&xs->xs_ic_dma, sc->sc_ctxsz * ici);
}

static inline struct xhci_trb *
xhci_ring_trbv(struct xhci_ring * const xr, u_int idx)
{
	return KERNADDR(&xr->xr_dma, XHCI_TRB_SIZE * idx);
}

static inline bus_addr_t
xhci_ring_trbp(struct xhci_ring * const xr, u_int idx)
{
	return DMAADDR(&xr->xr_dma, XHCI_TRB_SIZE * idx);
}

static inline void
xhci_trb_put(struct xhci_trb * const trb, uint64_t parameter, uint32_t status,
    uint32_t control)
{
	trb->trb_0 = htole64(parameter);
	trb->trb_2 = htole32(status);
	trb->trb_3 = htole32(control);
}

static int
xhci_trb_get_idx(struct xhci_ring *xr, uint64_t trb_0, int *idx)
{
	/* base address of TRBs */
	bus_addr_t trbp = xhci_ring_trbp(xr, 0);

	/* trb_0 range sanity check */
	if (trb_0 == 0 || trb_0 < trbp ||
	    (trb_0 - trbp) % sizeof(struct xhci_trb) != 0 ||
	    (trb_0 - trbp) / sizeof(struct xhci_trb) >= xr->xr_ntrb) {
		return 1;
	}
	*idx = (trb_0 - trbp) / sizeof(struct xhci_trb);
	return 0;
}

static void xhci_free_slot(struct xhci_softc *, struct xhci_slot *);
static void xhci_set_dcba(struct xhci_softc * const, uint64_t, int);
static void xhci_rh_port_changed(struct xhci_softc * const, u_int);
static void xhci_rh_report(struct xhci_softc * const);
static void xhci_xfer_event(struct xhci_softc * const,
    const struct xhci_trb * const);

int
xhci_detach(struct xhci_softc *sc, int flags)
{
	int rv = 0;

	/* XXX unconfigure/free slots */

	/* verify: */
	xhci_rt_write_4(sc, XHCI_IMAN(0), 0);
	xhci_op_write_4(sc, XHCI_USBCMD, 0);
	/* do we need to wait for stop? */

	xhci_op_write_8(sc, XHCI_CRCR, 0);
	xhci_ring_free(sc, &sc->sc_cr);
	cv_destroy(&sc->sc_command_cv);
	cv_destroy(&sc->sc_cmdbusy_cv);

	xhci_rt_write_4(sc, XHCI_ERSTSZ(0), 0);
	xhci_rt_write_8(sc, XHCI_ERSTBA(0), 0);
	xhci_rt_write_8(sc, XHCI_ERDP(0), 0 | XHCI_ERDP_BUSY);
	xhci_ring_free(sc, &sc->sc_er);

	usb_freemem(&sc->sc_eventst_dma);

	xhci_op_write_8(sc, XHCI_DCBAAP, 0);
	usb_freemem(&sc->sc_dcbaa_dma);

	kmem_free(sc->sc_slots, sizeof(*sc->sc_slots) * sc->sc_maxslots);

	kmem_free(sc->sc_ctlrportbus,
	    howmany(sc->sc_maxports * sizeof(uint8_t), NBBY));
	kmem_free(sc->sc_ctlrportmap, sc->sc_maxports * sizeof(int));

	for (size_t j = 0; j < __arraycount(sc->sc_rhportmap); j++) {
		kmem_free(sc->sc_rhportmap[j], sc->sc_maxports * sizeof(int));
	}

	mutex_destroy(&sc->sc_rhlock);
	mutex_destroy(&sc->sc_lock);

	return rv;
}

static int
xhci_hc_reset(struct xhci_softc * const sc)
{
	uint32_t usbcmd, usbsts;
	int i;

	/* Check controller not ready */
	for (i = 0; i < XHCI_WAIT_CNR; i++) {
		usbsts = xhci_op_read_4(sc, XHCI_USBSTS);
		if ((usbsts & XHCI_STS_CNR) == 0)
			break;
		usb_delay_ms(&sc->sc_bus, 1);
	}
	if (i >= XHCI_WAIT_CNR) {
		aprint_error_dev(sc->sc_dev, "controller not ready timeout\n");
		return EIO;
	}

	/* Halt controller */
	usbcmd = 0;
	xhci_op_write_4(sc, XHCI_USBCMD, usbcmd);
	usb_delay_ms(&sc->sc_bus, 1);

	/* Reset controller */
	usbcmd = XHCI_CMD_HCRST;
	xhci_op_write_4(sc, XHCI_USBCMD, usbcmd);
	for (i = 0; i < XHCI_WAIT_HCRST; i++) {
		/*
		 * Wait 1ms first. Existing Intel xHCI requires 1ms delay to
		 * prevent system hang (Errata).
		 */
		usb_delay_ms(&sc->sc_bus, 1);
		usbcmd = xhci_op_read_4(sc, XHCI_USBCMD);
		if ((usbcmd & XHCI_CMD_HCRST) == 0)
			break;
	}
	if (i >= XHCI_WAIT_HCRST) {
		aprint_error_dev(sc->sc_dev, "host controller reset timeout\n");
		return EIO;
	}

	/* Check controller not ready */
	for (i = 0; i < XHCI_WAIT_CNR; i++) {
		usbsts = xhci_op_read_4(sc, XHCI_USBSTS);
		if ((usbsts & XHCI_STS_CNR) == 0)
			break;
		usb_delay_ms(&sc->sc_bus, 1);
	}
	if (i >= XHCI_WAIT_CNR) {
		aprint_error_dev(sc->sc_dev,
		    "controller not ready timeout after reset\n");
		return EIO;
	}

	return 0;
}

/* 7.2 xHCI Support Protocol Capability */
static void
xhci_id_protocols(struct xhci_softc *sc, bus_size_t ecp)
{
	XHCIHIST_FUNC(); XHCIHIST_CALLED();

	/* XXX Cache this lot */

	const uint32_t w0 = xhci_read_4(sc, ecp);
	const uint32_t w4 = xhci_read_4(sc, ecp + 4);
	const uint32_t w8 = xhci_read_4(sc, ecp + 8);
	const uint32_t wc __unused = xhci_read_4(sc, ecp + 0xc);

	aprint_debug_dev(sc->sc_dev,
	    " SP: 0x%08x 0x%08x 0x%08x 0x%08x\n", w0, w4, w8, wc);

	if (w4 != XHCI_XECP_USBID)
		return;

	const int major = XHCI_XECP_SP_W0_MAJOR(w0);
	const int minor = XHCI_XECP_SP_W0_MINOR(w0);
	const uint8_t cpo = XHCI_XECP_SP_W8_CPO(w8);
	const uint8_t cpc = XHCI_XECP_SP_W8_CPC(w8);

	const uint16_t mm = __SHIFTOUT(w0, __BITS(31, 16));
	switch (mm) {
	case 0x0200:
	case 0x0300:
	case 0x0301:
	case 0x0310:
	case 0x0320:
		aprint_debug_dev(sc->sc_dev, " %s ports %d - %d\n",
		    major == 3 ? "ss" : "hs", cpo, cpo + cpc - 1);
		if (major == 3)
			sc->sc_usb3nports += cpo + cpc - 1;
		else
			sc->sc_usb2nports += cpo + cpc - 1;
		break;
	default:
		aprint_error_dev(sc->sc_dev, " unknown major/minor (%d/%d)\n",
		    major, minor);
		return;
	}

	const size_t bus = (major == 3) ? 0 : 1;

	/* Index arrays with 0..n-1 where ports are numbered 1..n */
	for (size_t cp = cpo - 1; cp < cpo + cpc - 1; cp++) {
		if (sc->sc_ctlrportmap[cp] != 0) {
			aprint_error_dev(sc->sc_dev, "controller port %d "
			    "already assigned", (int)cp);
			continue;
		}

		sc->sc_ctlrportbus[cp / NBBY] |=
		    bus == 0 ? 0 : __BIT(cp % NBBY);

		const size_t rhp = sc->sc_rhportcount[bus]++;

		KASSERTMSG(sc->sc_rhportmap[bus][rhp] == 0,
		    "bus %zu rhp %zu is %d", bus, rhp,
		    sc->sc_rhportmap[bus][rhp]);

		sc->sc_rhportmap[bus][rhp] = cp + 1;
		sc->sc_ctlrportmap[cp] = rhp + 1;
	}
}

/* Process extended capabilities */
static void
xhci_ecp(struct xhci_softc *sc)
{
	XHCIHIST_FUNC(); XHCIHIST_CALLED();

	bus_size_t ecp = XHCI_HCC_XECP(sc->sc_hcc) * 4;
	while (ecp != 0) {
		uint32_t ecr = xhci_read_4(sc, ecp);
		aprint_debug_dev(sc->sc_dev, "ECR: 0x%08x\n", ecr);
		switch (XHCI_XECP_ID(ecr)) {
		case XHCI_ID_PROTOCOLS: {
			xhci_id_protocols(sc, ecp);
			break;
		}
		case XHCI_ID_USB_LEGACY: {
			uint8_t bios_sem;

			/* Take host controller ownership from BIOS */
			bios_sem = xhci_read_1(sc, ecp + XHCI_XECP_BIOS_SEM);
			if (bios_sem) {
				/* sets xHCI to be owned by OS */
				xhci_write_1(sc, ecp + XHCI_XECP_OS_SEM, 1);
				aprint_debug_dev(sc->sc_dev,
				    "waiting for BIOS to give up control\n");
				for (int i = 0; i < 5000; i++) {
					bios_sem = xhci_read_1(sc, ecp +
					    XHCI_XECP_BIOS_SEM);
					if (bios_sem == 0)
						break;
					DELAY(1000);
				}
				if (bios_sem) {
					aprint_error_dev(sc->sc_dev,
					    "timed out waiting for BIOS\n");
				}
			}
			break;
		}
		default:
			break;
		}
		ecr = xhci_read_4(sc, ecp);
		if (XHCI_XECP_NEXT(ecr) == 0) {
			ecp = 0;
		} else {
			ecp += XHCI_XECP_NEXT(ecr) * 4;
		}
	}
}

void
xhci_start(struct xhci_softc *sc)
{
	xhci_rt_write_4(sc, XHCI_IMAN(0), XHCI_IMAN_INTR_ENA);
	if ((sc->sc_quirks & XHCI_QUIRK_INTEL) != 0)
		/* Intel xhci needs interrupt rate moderated. */
		xhci_rt_write_4(sc, XHCI_IMOD(0), XHCI_IMOD_DEFAULT_LP);
	else
		xhci_rt_write_4(sc, XHCI_IMOD(0), 0);
	aprint_debug_dev(sc->sc_dev, "current IMOD %u\n",
	    xhci_rt_read_4(sc, XHCI_IMOD(0)));

	/* Go! */
	xhci_op_write_4(sc, XHCI_USBCMD, XHCI_CMD_INTE|XHCI_CMD_RS);
	aprint_debug_dev(sc->sc_dev, "USBCMD 0x%08x\n",
	    xhci_op_read_4(sc, XHCI_USBCMD));
}

int
xhci_init(struct xhci_softc *sc)
{
	bus_size_t bsz;
	uint32_t hcs1, hcs2, dboff, rtsoff;
	uint32_t hcs3 __unused;
	uint32_t pagesize, config;
	int i = 0;
	uint16_t hciversion;
	uint8_t caplength;

	XHCIHIST_FUNC(); XHCIHIST_CALLED();

	caplength = xhci_read_1(sc, XHCI_CAPLENGTH);
	hciversion = xhci_read_2(sc, XHCI_HCIVERSION);

	if (hciversion < XHCI_HCIVERSION_0_96 ||
	    hciversion >= 0x0200) {
		aprint_normal_dev(sc->sc_dev,
		    "xHCI version %x.%x not known to be supported\n",
		    (hciversion >> 8) & 0xff, (hciversion >> 0) & 0xff);
	} else {
		aprint_verbose_dev(sc->sc_dev, "xHCI version %x.%x\n",
		    (hciversion >> 8) & 0xff, (hciversion >> 0) & 0xff);
	}

	if (bus_space_subregion(sc->sc_iot, sc->sc_ioh, 0, caplength,
	    &sc->sc_cbh) != 0) {
		aprint_error_dev(sc->sc_dev, "capability subregion failure\n");
		return ENOMEM;
	}

	hcs1 = xhci_cap_read_4(sc, XHCI_HCSPARAMS1);
	sc->sc_maxslots = XHCI_HCS1_MAXSLOTS(hcs1);
	sc->sc_maxintrs = XHCI_HCS1_MAXINTRS(hcs1);
	sc->sc_maxports = XHCI_HCS1_MAXPORTS(hcs1);
	hcs2 = xhci_cap_read_4(sc, XHCI_HCSPARAMS2);
	hcs3 = xhci_cap_read_4(sc, XHCI_HCSPARAMS3);
	aprint_debug_dev(sc->sc_dev,
	    "hcs1=%x hcs2=%x hcs3=%x\n", hcs1, hcs2, hcs3);

	sc->sc_hcc = xhci_cap_read_4(sc, XHCI_HCCPARAMS);
	sc->sc_ctxsz = XHCI_HCC_CSZ(sc->sc_hcc) ? 64 : 32;

	if (hciversion >= XHCI_HCIVERSION_1_1) {
		sc->sc_hcc2 = xhci_cap_read_4(sc, XHCI_HCCPARAMS2);
	}

	/* default all ports to bus 0, i.e. usb 3 */
	sc->sc_ctlrportbus = kmem_zalloc(
	    howmany(sc->sc_maxports * sizeof(uint8_t), NBBY), KM_SLEEP);
	sc->sc_ctlrportmap =
	    kmem_zalloc(sc->sc_maxports * sizeof(int), KM_SLEEP);

	/* controller port to bus roothub port map */
	for (size_t j = 0; j < __arraycount(sc->sc_rhportmap); j++) {
		sc->sc_rhportmap[j] =
		    kmem_zalloc(sc->sc_maxports * sizeof(int), KM_SLEEP);
	}

	/*
	 * Process all Extended Capabilities
	 */
	xhci_ecp(sc);

	bsz = XHCI_PORTSC(sc->sc_maxports);
	if (bus_space_subregion(sc->sc_iot, sc->sc_ioh, caplength, bsz,
	    &sc->sc_obh) != 0) {
		aprint_error_dev(sc->sc_dev, "operational subregion failure\n");
		return ENOMEM;
	}

	dboff = xhci_cap_read_4(sc, XHCI_DBOFF);
	if (bus_space_subregion(sc->sc_iot, sc->sc_ioh, dboff,
	    sc->sc_maxslots * 4, &sc->sc_dbh) != 0) {
		aprint_error_dev(sc->sc_dev, "doorbell subregion failure\n");
		return ENOMEM;
	}

	rtsoff = xhci_cap_read_4(sc, XHCI_RTSOFF);
	if (bus_space_subregion(sc->sc_iot, sc->sc_ioh, rtsoff,
	    sc->sc_maxintrs * 0x20, &sc->sc_rbh) != 0) {
		aprint_error_dev(sc->sc_dev, "runtime subregion failure\n");
		return ENOMEM;
	}

	int rv;
	rv = xhci_hc_reset(sc);
	if (rv != 0) {
		return rv;
	}

	if (sc->sc_vendor_init)
		sc->sc_vendor_init(sc);

	pagesize = xhci_op_read_4(sc, XHCI_PAGESIZE);
	aprint_debug_dev(sc->sc_dev, "PAGESIZE 0x%08x\n", pagesize);
	pagesize = ffs(pagesize);
	if (pagesize == 0) {
		aprint_error_dev(sc->sc_dev, "pagesize is 0\n");
		return EIO;
	}
	sc->sc_pgsz = 1 << (12 + (pagesize - 1));
	aprint_debug_dev(sc->sc_dev, "sc_pgsz 0x%08x\n", (uint32_t)sc->sc_pgsz);
	aprint_debug_dev(sc->sc_dev, "sc_maxslots 0x%08x\n",
	    (uint32_t)sc->sc_maxslots);
	aprint_debug_dev(sc->sc_dev, "sc_maxports %d\n", sc->sc_maxports);

	int err;
	sc->sc_maxspbuf = XHCI_HCS2_MAXSPBUF(hcs2);
	aprint_debug_dev(sc->sc_dev, "sc_maxspbuf %d\n", sc->sc_maxspbuf);
	if (sc->sc_maxspbuf != 0) {
		err = usb_allocmem(sc->sc_bus.ub_dmatag,
		    sizeof(uint64_t) * sc->sc_maxspbuf, sizeof(uint64_t),
		    USBMALLOC_ZERO, &sc->sc_spbufarray_dma);
		if (err) {
			aprint_error_dev(sc->sc_dev,
			    "spbufarray init fail, err %d\n", err);
			return ENOMEM;
		}

		sc->sc_spbuf_dma = kmem_zalloc(sizeof(*sc->sc_spbuf_dma) *
		    sc->sc_maxspbuf, KM_SLEEP);
		uint64_t *spbufarray = KERNADDR(&sc->sc_spbufarray_dma, 0);
		for (i = 0; i < sc->sc_maxspbuf; i++) {
			usb_dma_t * const dma = &sc->sc_spbuf_dma[i];
			/* allocate contexts */
			err = usb_allocmem(sc->sc_bus.ub_dmatag, sc->sc_pgsz,
			    sc->sc_pgsz, USBMALLOC_ZERO, dma);
			if (err) {
				aprint_error_dev(sc->sc_dev,
				    "spbufarray_dma init fail, err %d\n", err);
				rv = ENOMEM;
				goto bad1;
			}
			spbufarray[i] = htole64(DMAADDR(dma, 0));
			usb_syncmem(dma, 0, sc->sc_pgsz,
			    BUS_DMASYNC_PREREAD|BUS_DMASYNC_PREWRITE);
		}

		usb_syncmem(&sc->sc_spbufarray_dma, 0,
		    sizeof(uint64_t) * sc->sc_maxspbuf, BUS_DMASYNC_PREWRITE);
	}

	sc->sc_isthresh = XHCI_HCS2_IST(hcs2);
	aprint_debug_dev(sc->sc_dev, "sc_isthresh %d\n", sc->sc_isthresh);

	/*
	 * xHI 5.3.4
	 * If bit[3] is 0, IST is number of microframes in bit[2:0]
	 * If bit[3] is 1, IST is number of frames in bit[2:0]
	 */
	if (sc->sc_isthresh & 0x8) {
		sc->sc_isthresh = (sc->sc_isthresh & 0x7) *
		    USB_UFRAMES_PER_FRAME;
	}

	config = xhci_op_read_4(sc, XHCI_CONFIG);
	config &= ~0xFF;
	config |= sc->sc_maxslots & 0xFF;
	xhci_op_write_4(sc, XHCI_CONFIG, config);

	err = xhci_ring_init(sc, &sc->sc_cr, XHCI_COMMAND_RING_TRBS,
	    XHCI_COMMAND_RING_SEGMENTS_ALIGN);
	if (err) {
		aprint_error_dev(sc->sc_dev, "command ring init fail, err %d\n",
		    err);
		rv = ENOMEM;
		goto bad1;
	}

	err = xhci_ring_init(sc, &sc->sc_er, XHCI_EVENT_RING_TRBS,
	    XHCI_EVENT_RING_SEGMENTS_ALIGN);
	if (err) {
		aprint_error_dev(sc->sc_dev, "event ring init fail, err %d\n",
		    err);
		rv = ENOMEM;
		goto bad2;
	}

	usb_dma_t *dma;
	size_t size;
	size_t align;

	dma = &sc->sc_eventst_dma;
	size = roundup2(XHCI_EVENT_RING_SEGMENTS * XHCI_ERSTE_SIZE,
	    XHCI_EVENT_RING_SEGMENT_TABLE_ALIGN);
	KASSERTMSG(size <= (512 * 1024), "eventst size %zu too large", size);
	align = XHCI_EVENT_RING_SEGMENT_TABLE_ALIGN;
	err = usb_allocmem(sc->sc_bus.ub_dmatag, size, align,
	    USBMALLOC_ZERO, dma);
	if (err) {
		aprint_error_dev(sc->sc_dev, "eventst init fail, err %d\n",
		    err);
		rv = ENOMEM;
		goto bad3;
	}

	dma = &sc->sc_dcbaa_dma;
	size = (1 + sc->sc_maxslots) * sizeof(uint64_t);
	KASSERTMSG(size <= 2048, "dcbaa size %zu too large", size);
	align = XHCI_DEVICE_CONTEXT_BASE_ADDRESS_ARRAY_ALIGN;
	err = usb_allocmem(sc->sc_bus.ub_dmatag, size, align,
	    USBMALLOC_ZERO, dma);
	if (err) {
		aprint_error_dev(sc->sc_dev, "dcbaa init fail, err %d\n", err);
		rv = ENOMEM;
		goto bad4;
	}

	if (sc->sc_maxspbuf != 0) {
		/*
		 * DCBA entry 0 hold the scratchbuf array pointer.
		 */
		*(uint64_t *)KERNADDR(dma, 0) =
		    htole64(DMAADDR(&sc->sc_spbufarray_dma, 0));
		usb_syncmem(dma, 0, size, BUS_DMASYNC_PREWRITE);
	}

	sc->sc_slots = kmem_zalloc(sizeof(*sc->sc_slots) * sc->sc_maxslots,
	    KM_SLEEP);
	if (sc->sc_slots == NULL) {
		aprint_error_dev(sc->sc_dev, "slots init fail, err %d\n", err);
		rv = ENOMEM;
		goto bad;
	}

	cv_init(&sc->sc_command_cv, "xhcicmd");
	cv_init(&sc->sc_cmdbusy_cv, "xhcicmdq");
	mutex_init(&sc->sc_rhlock, MUTEX_DEFAULT, IPL_NONE);
	mutex_init(&sc->sc_lock, MUTEX_DEFAULT, IPL_SOFTUSB);
	spinlock_init(&sc->sc_intr_lock, "xhci_intr_lock");

	struct xhci_erste *erst;
	erst = KERNADDR(&sc->sc_eventst_dma, 0);
	erst[0].erste_0 = htole64(xhci_ring_trbp(sc->sc_er, 0));
	erst[0].erste_2 = htole32(sc->sc_er->xr_ntrb);
	erst[0].erste_3 = htole32(0);
	usb_syncmem(&sc->sc_eventst_dma, 0,
	    XHCI_ERSTE_SIZE * XHCI_EVENT_RING_SEGMENTS, BUS_DMASYNC_PREWRITE);

	xhci_rt_write_4(sc, XHCI_ERSTSZ(0), XHCI_EVENT_RING_SEGMENTS);
	xhci_rt_write_8(sc, XHCI_ERSTBA(0), DMAADDR(&sc->sc_eventst_dma, 0));
	xhci_rt_write_8(sc, XHCI_ERDP(0), xhci_ring_trbp(sc->sc_er, 0) |
	    XHCI_ERDP_BUSY);

	xhci_op_write_8(sc, XHCI_DCBAAP, DMAADDR(&sc->sc_dcbaa_dma, 0));
	xhci_op_write_8(sc, XHCI_CRCR, xhci_ring_trbp(sc->sc_cr, 0) |
	    sc->sc_cr->xr_cs);

	HEXDUMP("eventst", KERNADDR(&sc->sc_eventst_dma, 0),
	    XHCI_ERSTE_SIZE * XHCI_EVENT_RING_SEGMENTS);

	if ((sc->sc_quirks & XHCI_DEFERRED_START) == 0)
		xhci_start(sc);

	return 0;

 bad:
	if (sc->sc_slots) {
		kmem_free(sc->sc_slots, sizeof(*sc->sc_slots) *
		    sc->sc_maxslots);
		sc->sc_slots = NULL;
	}

	usb_freemem(&sc->sc_dcbaa_dma);
 bad4:
	usb_freemem(&sc->sc_eventst_dma);
 bad3:
	xhci_ring_free(sc, &sc->sc_er);
 bad2:
	xhci_ring_free(sc, &sc->sc_cr);
	i = sc->sc_maxspbuf;
 bad1:
	for (int j = 0; j < i; j++)
		usb_freemem(&sc->sc_spbuf_dma[j]);
	usb_freemem(&sc->sc_spbufarray_dma);

	return rv;
}

int
xhci_intr(void *v)
{
	struct xhci_softc * const sc = v;
	int ret = 0;

	XHCIHIST_FUNC(); XHCIHIST_CALLED();

	if (sc == NULL)
		return 0;

	spinlock(&sc->sc_intr_lock);

	if (sc->sc_dying)
		goto done;

	ret = xhci_intr1(sc);
	if (ret)
		schedule_deferred_work(sc->sc_softintr);
done:
	spinunlock(&sc->sc_intr_lock);
	return ret;
}

int
xhci_intr1(struct xhci_softc * const sc)
{
	uint32_t usbsts;
	uint32_t iman;

	XHCIHIST_FUNC();

	usbsts = xhci_op_read_4(sc, XHCI_USBSTS);
	XHCIHIST_CALLARGS("USBSTS 0x%08jx", usbsts, 0, 0, 0);
	if ((usbsts & (XHCI_STS_HSE | XHCI_STS_EINT | XHCI_STS_PCD |
	    XHCI_STS_HCE)) == 0) {
		return 0;
	}

	/*
	 * Clear EINT and other transient flags, to not misenterpret
	 * next shared interrupt. Also, to avoid race, EINT must be cleared
	 * before XHCI_IMAN_INTR_PEND is cleared.
	 */
	xhci_op_write_4(sc, XHCI_USBSTS, usbsts & ~XHCI_STS_RSVDP0);

#ifdef XHCI_DEBUG
	usbsts = xhci_op_read_4(sc, XHCI_USBSTS);
	DPRINTFN(16, "USBSTS 0x%08jx", usbsts, 0, 0, 0);
#endif

	iman = xhci_rt_read_4(sc, XHCI_IMAN(0));
	DPRINTFN(16, "IMAN0 0x%08jx", iman, 0, 0, 0);
	iman |= XHCI_IMAN_INTR_PEND;
	xhci_rt_write_4(sc, XHCI_IMAN(0), iman);

#ifdef XHCI_DEBUG
	iman = xhci_rt_read_4(sc, XHCI_IMAN(0));
	DPRINTFN(16, "IMAN0 0x%08jx", iman, 0, 0, 0);
	usbsts = xhci_op_read_4(sc, XHCI_USBSTS);
	DPRINTFN(16, "USBSTS 0x%08jx", usbsts, 0, 0, 0);
#endif

	return 1;
}

static void
xhci_host_dequeue(struct xhci_ring * const xr)
{
	/* When dequeueing the controller, update our struct copy too */
	memset(xr->xr_trb, 0, xr->xr_ntrb * XHCI_TRB_SIZE);
	usb_syncmem(&xr->xr_dma, 0, xr->xr_ntrb * XHCI_TRB_SIZE,
	    BUS_DMASYNC_PREWRITE);
	memset(xr->xr_cookies, 0, xr->xr_ntrb * sizeof(*xr->xr_cookies));

	xr->xr_ep = 0;
	xr->xr_cs = 1;
}

/* Process Command complete events */
static void
xhci_event_cmd(struct xhci_softc * const sc, const struct xhci_trb * const trb)
{
	uint64_t trb_0;
	uint32_t trb_2, trb_3;

	XHCIHIST_FUNC(); XHCIHIST_CALLED();

	KASSERT(mutex_owned(&sc->sc_lock));

	trb_0 = le64toh(trb->trb_0);
	trb_2 = le32toh(trb->trb_2);
	trb_3 = le32toh(trb->trb_3);

	if (trb_0 == sc->sc_command_addr) {
		sc->sc_resultpending = false;

		sc->sc_result_trb.trb_0 = trb_0;
		sc->sc_result_trb.trb_2 = trb_2;
		sc->sc_result_trb.trb_3 = trb_3;
		if (XHCI_TRB_2_ERROR_GET(trb_2) !=
		    XHCI_TRB_ERROR_SUCCESS) {
			DPRINTFN(1, "command completion "
			    "failure: 0x%016jx 0x%08jx 0x%08jx",
			    trb_0, trb_2, trb_3, 0);
		}
		cv_signal(&sc->sc_command_cv);
	} else {
		DPRINTFN(1, "spurious event: %#jx 0x%016jx "
		    "0x%08jx 0x%08jx", (uintptr_t)trb, trb_0, trb_2, trb_3);
	}
}

/*
 * Process events.
 * called from xhci_softintr
 */
static void
xhci_handle_event(struct xhci_softc * const sc,
    const struct xhci_trb * const trb)
{
	uint64_t trb_0;
	uint32_t trb_2, trb_3;

	XHCIHIST_FUNC();

	trb_0 = le64toh(trb->trb_0);
	trb_2 = le32toh(trb->trb_2);
	trb_3 = le32toh(trb->trb_3);

	XHCIHIST_CALLARGS("event: %#jx 0x%016jx 0x%08jx 0x%08jx",
	    (uintptr_t)trb, trb_0, trb_2, trb_3);

	/*
	 * 4.11.3.1, 6.4.2.1
	 * TRB Pointer is invalid for these completion codes.
	 */
	switch (XHCI_TRB_2_ERROR_GET(trb_2)) {
	case XHCI_TRB_ERROR_RING_UNDERRUN:
	case XHCI_TRB_ERROR_RING_OVERRUN:
	case XHCI_TRB_ERROR_VF_RING_FULL:
		return;
	default:
		if (trb_0 == 0) {
			return;
		}
		break;
	}

	switch (XHCI_TRB_3_TYPE_GET(trb_3)) {
	case XHCI_TRB_EVENT_TRANSFER:
		xhci_xfer_event(sc, trb);
		break;
	case XHCI_TRB_EVENT_CMD_COMPLETE:
		xhci_event_cmd(sc, trb);
		break;
	case XHCI_TRB_EVENT_PORT_STS_CHANGE:
		xhci_rh_port_changed(sc, (uint32_t)((trb_0 >> 24) & 0xff));
		xhci_rh_report(sc);
		break;
	default:
		break;
	}
}

void
xhci_softintr(void *v)
{
	struct xhci_softc * const sc = v;
	struct xhci_ring * const er = sc->sc_er;
	struct xhci_trb *trb;
	int i, j, k;

	XHCIHIST_FUNC();

	/* Deferred work in Syllable: the lock is not held by the caller. */
	mutex_enter(&sc->sc_lock);

	i = er->xr_ep;
	j = er->xr_cs;

	DPRINTFN(16, "er: xr_ep %jd xr_cs %jd", i, j, 0, 0);

	while (1) {
		usb_syncmem(&er->xr_dma, XHCI_TRB_SIZE * i, XHCI_TRB_SIZE,
		    BUS_DMASYNC_POSTREAD);
		trb = &er->xr_trb[i];
		k = (le32toh(trb->trb_3) & XHCI_TRB_3_CYCLE_BIT) ? 1 : 0;

		if (j != k)
			break;

		xhci_handle_event(sc, trb);

		i++;
		if (i == er->xr_ntrb) {
			i = 0;
			j ^= 1;
		}
	}

	er->xr_ep = i;
	er->xr_cs = j;

	xhci_rt_write_8(sc, XHCI_ERDP(0), xhci_ring_trbp(er, er->xr_ep) |
	    XHCI_ERDP_BUSY);

	DPRINTFN(16, "ends", 0, 0, 0, 0);

	mutex_exit(&sc->sc_lock);
}

static usbd_status
xhci_ring_init(struct xhci_softc * const sc, struct xhci_ring **xrp,
    size_t ntrb, size_t align)
{
	size_t size = ntrb * XHCI_TRB_SIZE;
	struct xhci_ring *xr;

	XHCIHIST_FUNC();
	XHCIHIST_CALLARGS("xr %#jx ntrb %#jx align %#jx",
	    (uintptr_t)*xrp, ntrb, align, 0);

	xr = kmem_zalloc(sizeof(struct xhci_ring), KM_SLEEP);
	DPRINTFN(1, "ring %#jx", (uintptr_t)xr, 0, 0, 0);

	int err = usb_allocmem(sc->sc_bus.ub_dmatag, size, align,
	    USBMALLOC_ZERO, &xr->xr_dma);
	if (err) {
		kmem_free(xr, sizeof(struct xhci_ring));
		DPRINTFN(1, "alloc xr_dma failed %jd", err, 0, 0, 0);
		return err;
	}
	mutex_init(&xr->xr_lock, MUTEX_DEFAULT, IPL_SOFTUSB);
	xr->xr_cookies = kmem_zalloc(sizeof(*xr->xr_cookies) * ntrb, KM_SLEEP);
	xr->xr_trb = xhci_ring_trbv(xr, 0);
	xr->xr_ntrb = ntrb;
	xr->is_halted = false;
	xhci_host_dequeue(xr);
	*xrp = xr;

	return USBD_NORMAL_COMPLETION;
}

static void
xhci_ring_free(struct xhci_softc * const sc, struct xhci_ring ** const xr)
{
	if (*xr == NULL)
		return;

	usb_freemem(&(*xr)->xr_dma);
	mutex_destroy(&(*xr)->xr_lock);
	kmem_free((*xr)->xr_cookies,
	    sizeof(*(*xr)->xr_cookies) * (*xr)->xr_ntrb);
	kmem_free(*xr, sizeof(struct xhci_ring));
	*xr = NULL;
}

static void
xhci_ring_put(struct xhci_softc * const sc, struct xhci_ring * const xr,
    void *cookie, struct xhci_soft_trb * const trbs, size_t ntrbs)
{
	size_t i;
	u_int ri;
	u_int cs;
	uint64_t parameter;
	uint32_t status;
	uint32_t control;

	XHCIHIST_FUNC();
	XHCIHIST_CALLARGS("%#jx xr_ep %#jx xr_cs %ju",
	    (uintptr_t)xr, xr->xr_ep, xr->xr_cs, 0);

	KASSERTMSG(ntrbs < xr->xr_ntrb, "ntrbs %zu, xr->xr_ntrb %u",
	    ntrbs, xr->xr_ntrb);
	for (i = 0; i < ntrbs; i++) {
		DPRINTFN(12, "xr %#jx trbs %#jx num %ju", (uintptr_t)xr,
		    (uintptr_t)trbs, i, 0);
		DPRINTFN(12, " 0x%016jx 0x%08jx 0x%08jx",
		    trbs[i].trb_0, trbs[i].trb_2, trbs[i].trb_3, 0);
		KASSERTMSG(XHCI_TRB_3_TYPE_GET(trbs[i].trb_3) !=
		    XHCI_TRB_TYPE_LINK, "trbs[%zu].trb3 %#x", i, trbs[i].trb_3);
	}

	ri = xr->xr_ep;
	cs = xr->xr_cs;

	/*
	 * Although the xhci hardware can do scatter/gather dma from
	 * arbitrary sized buffers, there is a non-obvious restriction
	 * that a LINK trb is only allowed at the end of a burst of
	 * transfers - which might be 16kB.
	 * Arbitrary aligned LINK trb definitely fail on Ivy bridge.
	 * The simple solution is not to allow a LINK trb in the middle
	 * of anything - as here.
	 * XXX: (dsl) There are xhci controllers out there (eg some made by
	 * ASMedia) that seem to lock up if they process a LINK trb but
	 * cannot process the linked-to trb yet.
	 * The code should write the 'cycle' bit on the link trb AFTER
	 * adding the other trb.
	 */
	u_int firstep = xr->xr_ep;
	u_int firstcs = xr->xr_cs;

	for (i = 0; i < ntrbs; ) {
		u_int oldri = ri;
		u_int oldcs = cs;

		if (ri >= (xr->xr_ntrb - 1)) {
			/* Put Link TD at the end of ring */
			parameter = xhci_ring_trbp(xr, 0);
			status = 0;
			control = XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_LINK) |
			    XHCI_TRB_3_TC_BIT;
			xr->xr_cookies[ri] = NULL;
			xr->xr_ep = 0;
			xr->xr_cs ^= 1;
			ri = xr->xr_ep;
			cs = xr->xr_cs;
		} else {
			parameter = trbs[i].trb_0;
			status = trbs[i].trb_2;
			control = trbs[i].trb_3;

			xr->xr_cookies[ri] = cookie;
			ri++;
			i++;
		}
		/*
		 * If this is a first TRB, mark it invalid to prevent
		 * xHC from running it immediately.
		 */
		if (oldri == firstep) {
			if (oldcs) {
				control &= ~XHCI_TRB_3_CYCLE_BIT;
			} else {
				control |= XHCI_TRB_3_CYCLE_BIT;
			}
		} else {
			if (oldcs) {
				control |= XHCI_TRB_3_CYCLE_BIT;
			} else {
				control &= ~XHCI_TRB_3_CYCLE_BIT;
			}
		}
		xhci_trb_put(&xr->xr_trb[oldri], parameter, status, control);
		usb_syncmem(&xr->xr_dma, XHCI_TRB_SIZE * oldri,
		    XHCI_TRB_SIZE * 1, BUS_DMASYNC_PREWRITE);
	}

	/* Now invert cycle bit of first TRB */
	if (firstcs) {
		xr->xr_trb[firstep].trb_3 |= htole32(XHCI_TRB_3_CYCLE_BIT);
	} else {
		xr->xr_trb[firstep].trb_3 &= ~htole32(XHCI_TRB_3_CYCLE_BIT);
	}
	usb_syncmem(&xr->xr_dma, XHCI_TRB_SIZE * firstep,
	    XHCI_TRB_SIZE * 1, BUS_DMASYNC_PREWRITE);

	xr->xr_ep = ri;
	xr->xr_cs = cs;

	DPRINTFN(12, "%#jx xr_ep %#jx xr_cs %ju", (uintptr_t)xr, xr->xr_ep,
	    xr->xr_cs, 0);
}

/*
 * Stop execution commands, purge all commands on command ring, and
 * rewind dequeue pointer.
 */
static void
xhci_abort_command(struct xhci_softc *sc)
{
	struct xhci_ring * const cr = sc->sc_cr;
	uint64_t crcr;
	int i;

	XHCIHIST_FUNC();
	XHCIHIST_CALLARGS("command %#jx timeout, aborting",
	    sc->sc_command_addr, 0, 0, 0);

	mutex_enter(&cr->xr_lock);

	/* 4.6.1.2 Aborting a Command */
	crcr = xhci_op_read_8(sc, XHCI_CRCR);
	xhci_op_write_8(sc, XHCI_CRCR, crcr | XHCI_CRCR_LO_CA);

	for (i = 0; i < 500; i++) {
		crcr = xhci_op_read_8(sc, XHCI_CRCR);
		if ((crcr & XHCI_CRCR_LO_CRR) == 0)
			break;
		usb_delay_ms(&sc->sc_bus, 1);
	}
	if ((crcr & XHCI_CRCR_LO_CRR) != 0) {
		DPRINTFN(1, "Command Abort timeout", 0, 0, 0, 0);
		/* reset HC here? */
	}

	/* reset command ring dequeue pointer */
	cr->xr_ep = 0;
	cr->xr_cs = 1;
	xhci_op_write_8(sc, XHCI_CRCR, xhci_ring_trbp(cr, 0) | cr->xr_cs);

	mutex_exit(&cr->xr_lock);
}

/*
 * Put a command on command ring, ring bell, set timer, and cv_timedwait.
 * Command completion is notified by cv_signal from xhci_event_cmd()
 * (called from xhci_softint), or timed-out.
 * The completion code is copied to sc->sc_result_trb in xhci_event_cmd(),
 * then do_command examines it.
 */
static usbd_status
xhci_do_command_locked(struct xhci_softc * const sc,
    struct xhci_soft_trb * const trb, int timeout)
{
	struct xhci_ring * const cr = sc->sc_cr;
	usbd_status err;

	XHCIHIST_FUNC();
	XHCIHIST_CALLARGS("input: 0x%016jx 0x%08jx 0x%08jx",
	    trb->trb_0, trb->trb_2, trb->trb_3, 0);

	KASSERT(mutex_owned(&sc->sc_lock));

	while (sc->sc_command_addr != 0)
		cv_wait(&sc->sc_cmdbusy_cv, &sc->sc_lock);

	/*
	 * If enqueue pointer points at last of ring, it's Link TRB,
	 * command TRB will be stored in 0th TRB.
	 */
	if (cr->xr_ep == cr->xr_ntrb - 1)
		sc->sc_command_addr = xhci_ring_trbp(cr, 0);
	else
		sc->sc_command_addr = xhci_ring_trbp(cr, cr->xr_ep);

	sc->sc_resultpending = true;

	mutex_enter(&cr->xr_lock);
	xhci_ring_put(sc, cr, NULL, trb, 1);
	mutex_exit(&cr->xr_lock);

	xhci_db_write_4(sc, XHCI_DOORBELL(0), 0);

	while (sc->sc_resultpending) {
		if (cv_timedwait(&sc->sc_command_cv, &sc->sc_lock,
		    (bigtime_t)timeout * 1000) == EWOULDBLOCK) {
			xhci_abort_command(sc);
			err = USBD_TIMEOUT;
			goto timedout;
		}
	}

	trb->trb_0 = sc->sc_result_trb.trb_0;
	trb->trb_2 = sc->sc_result_trb.trb_2;
	trb->trb_3 = sc->sc_result_trb.trb_3;

	DPRINTFN(12, "output: 0x%016jx 0x%08jx 0x%08jx",
	    trb->trb_0, trb->trb_2, trb->trb_3, 0);

	switch (XHCI_TRB_2_ERROR_GET(trb->trb_2)) {
	case XHCI_TRB_ERROR_SUCCESS:
		err = USBD_NORMAL_COMPLETION;
		break;
	default:
	case 192 ... 223:
		DPRINTFN(5, "error %#jx",
		    XHCI_TRB_2_ERROR_GET(trb->trb_2), 0, 0, 0);
		err = USBD_IOERROR;
		break;
	case 224 ... 255:
		err = USBD_NORMAL_COMPLETION;
		break;
	}

timedout:
	sc->sc_resultpending = false;
	sc->sc_command_addr = 0;
	cv_broadcast(&sc->sc_cmdbusy_cv);

	return err;
}

static usbd_status
xhci_do_command(struct xhci_softc * const sc, struct xhci_soft_trb * const trb,
    int timeout)
{

	mutex_enter(&sc->sc_lock);
	usbd_status ret = xhci_do_command_locked(sc, trb, timeout);
	mutex_exit(&sc->sc_lock);

	return ret;
}

/*
 * A command that does nothing: the controller answers it through the
 * event ring and its interrupt, or it does not work.
 */
int
xhci_noop_command(struct xhci_softc * const sc)
{
	struct xhci_soft_trb trb;

	trb.trb_0 = 0;
	trb.trb_2 = 0;
	trb.trb_3 = XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_NOOP_CMD);

	return xhci_do_command(sc, &trb, USBD_DEFAULT_TIMEOUT) ==
	    USBD_NORMAL_COMPLETION ? 0 : -EIO;
}

static usbd_status
xhci_enable_slot(struct xhci_softc * const sc, uint8_t * const slotp)
{
	struct xhci_soft_trb trb;
	usbd_status err;

	XHCIHIST_FUNC(); XHCIHIST_CALLED();

	trb.trb_0 = 0;
	trb.trb_2 = 0;
	trb.trb_3 = XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_ENABLE_SLOT);

	err = xhci_do_command(sc, &trb, USBD_DEFAULT_TIMEOUT);
	if (err != USBD_NORMAL_COMPLETION) {
		return err;
	}

	*slotp = XHCI_TRB_3_SLOT_GET(trb.trb_3);

	return err;
}

static usbd_status
xhci_disable_slot(struct xhci_softc * const sc, uint8_t slot)
{
	struct xhci_soft_trb trb;
	struct xhci_slot *xs;
	usbd_status err;

	XHCIHIST_FUNC(); XHCIHIST_CALLED();

	if (sc->sc_dying)
		return USBD_IOERROR;

	trb.trb_0 = 0;
	trb.trb_2 = 0;
	trb.trb_3 = XHCI_TRB_3_SLOT_SET(slot) |
	    XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_DISABLE_SLOT);

	err = xhci_do_command_locked(sc, &trb, USBD_DEFAULT_TIMEOUT);

	if (!err) {
		xs = &sc->sc_slots[slot];
		if (xs->xs_idx != 0) {
			xhci_free_slot(sc, xs);
			xhci_set_dcba(sc, 0, slot);
			memset(xs, 0, sizeof(*xs));
		}
	}

	return err;
}

static usbd_status
xhci_address_device(struct xhci_softc * const sc,
    uint64_t icp, uint8_t slot_id, bool bsr)
{
	struct xhci_soft_trb trb;
	usbd_status err;

	XHCIHIST_FUNC();
	if (bsr) {
		XHCIHIST_CALLARGS("icp %#jx slot %#jx with bsr",
		    icp, slot_id, 0, 0);
	} else {
		XHCIHIST_CALLARGS("icp %#jx slot %#jx nobsr",
		    icp, slot_id, 0, 0);
	}

	trb.trb_0 = icp;
	trb.trb_2 = 0;
	trb.trb_3 = XHCI_TRB_3_SLOT_SET(slot_id) |
	    XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_ADDRESS_DEVICE) |
	    (bsr ? XHCI_TRB_3_BSR_BIT : 0);

	err = xhci_do_command(sc, &trb, USBD_DEFAULT_TIMEOUT);

	if (XHCI_TRB_2_ERROR_GET(trb.trb_2) == XHCI_TRB_ERROR_NO_SLOTS)
		err = USBD_NO_ADDR;

	return err;
}

static usbd_status
xhci_update_ep0_mps(struct xhci_softc * const sc,
    struct xhci_slot * const xs, u_int mps)
{
	struct xhci_soft_trb trb;
	usbd_status err;
	uint32_t * cp;

	XHCIHIST_FUNC();
	XHCIHIST_CALLARGS("slot %ju mps %ju", xs->xs_idx, mps, 0, 0);

	cp = xhci_slot_get_icv(sc, xs, XHCI_ICI_INPUT_CONTROL);
	cp[0] = htole32(0);
	cp[1] = htole32(XHCI_INCTX_1_ADD_MASK(XHCI_DCI_EP_CONTROL));

	cp = xhci_slot_get_icv(sc, xs, xhci_dci_to_ici(XHCI_DCI_EP_CONTROL));
	cp[1] &= ~htole32(XHCI_EPCTX_1_MAXP_SIZE_MASK);
	cp[1] |= htole32(XHCI_EPCTX_1_MAXP_SIZE_SET(mps));

	/* sync input contexts before they are read from memory */
	usb_syncmem(&xs->xs_ic_dma, 0, sc->sc_pgsz, BUS_DMASYNC_PREWRITE);
	HEXDUMP("input context", xhci_slot_get_icv(sc, xs, 0),
	    sc->sc_ctxsz * 4);

	trb.trb_0 = xhci_slot_get_icp(sc, xs, 0);
	trb.trb_2 = 0;
	trb.trb_3 = XHCI_TRB_3_SLOT_SET(xs->xs_idx) |
	    XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_EVALUATE_CTX);

	err = xhci_do_command(sc, &trb, USBD_DEFAULT_TIMEOUT);
	return err;
}

static void
xhci_set_dcba(struct xhci_softc * const sc, uint64_t dcba, int si)
{
	uint64_t * const dcbaa = KERNADDR(&sc->sc_dcbaa_dma, 0);

	XHCIHIST_FUNC();
	XHCIHIST_CALLARGS("dcbaa %#jx dc 0x%016jx slot %jd",
	    (uintptr_t)&dcbaa[si], dcba, si, 0);

	dcbaa[si] = htole64(dcba);
	usb_syncmem(&sc->sc_dcbaa_dma, si * sizeof(uint64_t), sizeof(uint64_t),
	    BUS_DMASYNC_PREWRITE);
}

static usbd_status
xhci_init_slot(struct xhci_softc * const sc, uint32_t slot)
{
	struct xhci_slot *xs;

	XHCIHIST_FUNC();
	XHCIHIST_CALLARGS("slot %ju", slot, 0, 0, 0);

	xs = &sc->sc_slots[slot];

	/* allocate contexts */
	int err = usb_allocmem(sc->sc_bus.ub_dmatag, sc->sc_pgsz, sc->sc_pgsz,
	    USBMALLOC_ZERO, &xs->xs_dc_dma);
	if (err) {
		DPRINTFN(1, "failed to allocmem output device context %jd",
		    err, 0, 0, 0);
		return USBD_NOMEM;
	}

	err = usb_allocmem(sc->sc_bus.ub_dmatag, sc->sc_pgsz, sc->sc_pgsz,
	    USBMALLOC_ZERO, &xs->xs_ic_dma);
	if (err) {
		DPRINTFN(1, "failed to allocmem input device context %jd",
		    err, 0, 0, 0);
		goto bad1;
	}

	memset(&xs->xs_xr[0], 0, sizeof(xs->xs_xr));
	xs->xs_idx = slot;

	return USBD_NORMAL_COMPLETION;

bad1:
	usb_freemem(&xs->xs_dc_dma);
	xs->xs_idx = 0;
	return USBD_NOMEM;
}

static void
xhci_free_slot(struct xhci_softc *sc, struct xhci_slot *xs)
{
	u_int dci;

	XHCIHIST_FUNC();
	XHCIHIST_CALLARGS("slot %ju", xs->xs_idx, 0, 0, 0);

	/* deallocate all allocated rings in the slot */
	for (dci = XHCI_DCI_SLOT; dci <= XHCI_MAX_DCI; dci++) {
		if (xs->xs_xr[dci] != NULL)
			xhci_ring_free(sc, &xs->xs_xr[dci]);
	}
	usb_freemem(&xs->xs_ic_dma);
	usb_freemem(&xs->xs_dc_dma);
	xs->xs_idx = 0;
}

/*
 * Syllable's USB stack.
 *
 * What follows is written for Syllable's stack and stands where the
 * functions for NetBSD's stood (xhci_new_device, xhci_roothub_ctrl, the
 * root_intr methods). The stack sees one bus with one root hub, whose
 * port n is the controller's port n.
 */

USB_bus_s *g_psBus;

/* Requests to a hub, as the stack sends them: type in the high byte */
#define XHCI_RH_DEVICE_IN	0x8000
#define XHCI_RH_DEVICE_OUT	0x0000
#define XHCI_RH_HUB_IN		0xa000
#define XHCI_RH_HUB_OUT		0x2000
#define XHCI_RH_PORT_IN		0xa300
#define XHCI_RH_PORT_OUT	0x2300

/* Port features and status bits of the USB hub class */
#define XHCI_RH_FEAT_ENABLE		1
#define XHCI_RH_FEAT_RESET		4
#define XHCI_RH_FEAT_POWER		8
#define XHCI_RH_FEAT_C_CONNECTION	16
#define XHCI_RH_FEAT_C_ENABLE		17
#define XHCI_RH_FEAT_C_OVER_CURRENT	19
#define XHCI_RH_FEAT_C_RESET		20

#define XHCI_RH_STAT_CONNECTION		0x0001
#define XHCI_RH_STAT_ENABLE		0x0002
#define XHCI_RH_STAT_OVERCURRENT	0x0008
#define XHCI_RH_STAT_RESET		0x0010
#define XHCI_RH_STAT_POWER		0x0100
#define XHCI_RH_STAT_LOW_SPEED		0x0200
#define XHCI_RH_STAT_HIGH_SPEED		0x0400

/* The stack's hub code has room for 16 ports */
#define XHCI_RH_MAX_PORTS	16

static const uint8_t xhci_rh_dev_descriptor[18] = {
	0x12,		/* bLength */
	0x01,		/* bDescriptorType: device */
	0x00, 0x02,	/* bcdUSB: 2.0 */
	0x09,		/* bDeviceClass: hub */
	0x00,		/* bDeviceSubClass */
	0x01,		/* bDeviceProtocol: one transaction translator */
	0x08,		/* bMaxPacketSize0 */
	0x00, 0x00,	/* idVendor */
	0x00, 0x00,	/* idProduct */
	0x00, 0x01,	/* bcdDevice */
	0x03,		/* iManufacturer */
	0x02,		/* iProduct */
	0x01,		/* iSerialNumber */
	0x01		/* bNumConfigurations */
};

static const uint8_t xhci_rh_config_descriptor[] = {
	/* one configuration */
	0x09,		/* bLength */
	0x02,		/* bDescriptorType: configuration */
	0x19, 0x00,	/* wTotalLength */
	0x01,		/* bNumInterfaces */
	0x01,		/* bConfigurationValue */
	0x00,		/* iConfiguration */
	0x40,		/* bmAttributes: self-powered */
	0x00,		/* MaxPower */
	/* one interface */
	0x09,		/* bLength */
	0x04,		/* bDescriptorType: interface */
	0x00,		/* bInterfaceNumber */
	0x00,		/* bAlternateSetting */
	0x01,		/* bNumEndpoints */
	0x09,		/* bInterfaceClass: hub */
	0x00,		/* bInterfaceSubClass */
	0x00,		/* bInterfaceProtocol */
	0x00,		/* iInterface */
	/* one endpoint: status change */
	0x07,		/* bLength */
	0x05,		/* bDescriptorType: endpoint */
	0x81,		/* bEndpointAddress: in, 1 */
	0x03,		/* bmAttributes: interrupt */
	0x04, 0x00,	/* wMaxPacketSize */
	0x0c		/* bInterval */
};

static inline struct xhci_softc *
xhci_bus2sc(USB_bus_driver_s *bus)
{
	return bus->pHCPrivate;
}

/* Hand a packet back to the stack */
static void
xhci_packet_done(USB_packet_s *urb, int status, int len)
{
	urb->nStatus = status;
	urb->nActualLength = len;
	if (urb->pComplete != NULL)
		urb->pComplete(urb);
}

/*
 * The root hub's status change packet. The stack hands it over once and
 * it stays here: it is completed each time a port has changed, without
 * a timer. Called with sc_lock held.
 */
static void
xhci_rh_report(struct xhci_softc * const sc)
{
	USB_packet_s * const urb = sc->sc_rh_packet;
	int len = 1 + sc->sc_rhports / NBBY;
	int i;

	if (urb == NULL || sc->sc_rh_changed == 0)
		return;

	if (len > urb->nBufferLength)
		len = urb->nBufferLength;
	for (i = 0; i < len; i++)
		urb->pBuffer[i] = sc->sc_rh_changed >> (i * NBBY);
	sc->sc_rh_changed = 0;

	xhci_packet_done(urb, 0, len);
	urb->nStatus = -EINPROGRESS;
}

/* A port status change event. Called with sc_lock held. */
static void
xhci_rh_port_changed(struct xhci_softc * const sc, u_int port)
{
	if (port >= 1 && port <= sc->sc_rhports)
		sc->sc_rh_changed |= 1 << port;
}

static int
xhci_rh_intr(struct xhci_softc * const sc, USB_packet_s *urb)
{
	u_int port;

	mutex_enter(&sc->sc_lock);
	if (sc->sc_rh_packet != NULL) {
		mutex_exit(&sc->sc_lock);
		return -EBUSY;
	}
	urb->nStatus = -EINPROGRESS;
	sc->sc_rh_packet = urb;

	/* what changed before the stack asked, at the start for one */
	for (port = 1; port <= sc->sc_rhports; port++) {
		if (xhci_op_read_4(sc, XHCI_PORTSC(port)) &
		    (XHCI_PS_CSC | XHCI_PS_PEC | XHCI_PS_OCC | XHCI_PS_PRC))
			sc->sc_rh_changed |= 1 << port;
	}
	xhci_rh_report(sc);
	mutex_exit(&sc->sc_lock);
	return 0;
}

static int
xhci_rh_control(struct xhci_softc * const sc, USB_packet_s *urb)
{
	const USB_request_s * const req = (USB_request_s *)urb->pSetupPacket;
	const uint16_t type = (req->nRequestType << 8) | req->nRequest;
	const uint16_t value = req->nValue;
	const uint16_t index = req->nIndex;
	const uint16_t wlen = req->nLength;
	uint8_t * const buf = urb->pBuffer;
	const uint8_t *src = NULL;
	int status = 0;
	int len = 0;
	int port = 0;
	uint32_t v = 0;
	int i;

	if (wlen > urb->nBufferLength) {
		xhci_packet_done(urb, -EPIPE, 0);
		return 0;
	}

	mutex_enter(&sc->sc_rhlock);

	if (type == (XHCI_RH_PORT_IN | USB_REQ_GET_STATUS) ||
	    type == (XHCI_RH_PORT_OUT | USB_REQ_SET_FEATURE) ||
	    type == (XHCI_RH_PORT_OUT | USB_REQ_CLEAR_FEATURE)) {
		if ((index & 0xff) < 1 || (index & 0xff) > sc->sc_rhports) {
			mutex_exit(&sc->sc_rhlock);
			xhci_packet_done(urb, -EPIPE, 0);
			return 0;
		}
		port = XHCI_PORTSC(index & 0xff);
		v = xhci_op_read_4(sc, port);
	}

	switch (type) {
	case XHCI_RH_DEVICE_IN | USB_REQ_GET_STATUS:
		buf[0] = 1;	/* self-powered */
		buf[1] = 0;
		len = 2;
		break;
	case XHCI_RH_DEVICE_IN | USB_REQ_GET_CONFIGURATION:
		buf[0] = 1;
		len = 1;
		break;
	case XHCI_RH_DEVICE_OUT | USB_REQ_SET_ADDRESS:
	case XHCI_RH_DEVICE_OUT | USB_REQ_SET_CONFIGURATION:
	case XHCI_RH_DEVICE_OUT | USB_REQ_CLEAR_FEATURE:
	case XHCI_RH_DEVICE_OUT | USB_REQ_SET_FEATURE:
		break;
	case XHCI_RH_DEVICE_IN | USB_REQ_GET_DESCRIPTOR:
		switch (value >> 8) {
		case USB_DT_DEVICE:
			src = xhci_rh_dev_descriptor;
			len = sizeof(xhci_rh_dev_descriptor);
			break;
		case USB_DT_CONFIG:
			src = xhci_rh_config_descriptor;
			len = sizeof(xhci_rh_config_descriptor);
			break;
		case USB_DT_STRING:
			len = g_psBus->root_hub_string(value & 0xff,
			    sc->sc_pci.nDevice, "xHCI", buf, wlen);
			if (len < 0)
				status = -EPIPE;
			break;
		default:
			status = -EPIPE;
			break;
		}
		break;

	/* Hub requests */
	case XHCI_RH_HUB_IN | USB_REQ_GET_DESCRIPTOR:
		i = 1 + sc->sc_rhports / NBBY;
		len = 7 + 2 * i;
		if (len > wlen)
			len = wlen;
		memset(buf, 0, len);
		if (len >= 7) {
			buf[0] = 7 + 2 * i;	/* bDescLength */
			buf[1] = 0x29;		/* bDescriptorType: hub */
			buf[2] = sc->sc_rhports;
			buf[3] = 0x02;		/* power is not switched */
			buf[5] = 10;		/* bPwrOn2PwrGood, in 2 ms */
		}
		for (i = 7 + i; i < len; i++)
			buf[i] = 0xff;		/* PortPwrCtrlMask */
		break;
	case XHCI_RH_HUB_IN | USB_REQ_GET_STATUS:
		memset(buf, 0, 4);
		len = 4;
		break;
	case XHCI_RH_HUB_OUT | USB_REQ_CLEAR_FEATURE:
	case XHCI_RH_HUB_OUT | USB_REQ_SET_FEATURE:
		break;

	case XHCI_RH_PORT_IN | USB_REQ_GET_STATUS:
		i = 0;
		if (v & XHCI_PS_CCS)	i |= XHCI_RH_STAT_CONNECTION;
		if (v & XHCI_PS_PED)	i |= XHCI_RH_STAT_ENABLE;
		if (v & XHCI_PS_OCA)	i |= XHCI_RH_STAT_OVERCURRENT;
		if (v & XHCI_PS_PR)	i |= XHCI_RH_STAT_RESET;
		if (v & XHCI_PS_PP)	i |= XHCI_RH_STAT_POWER;
		if (XHCI_PS_SPEED_GET(v) == XHCI_PS_SPEED_LS)
			i |= XHCI_RH_STAT_LOW_SPEED;
		if (XHCI_PS_SPEED_GET(v) == XHCI_PS_SPEED_HS)
			i |= XHCI_RH_STAT_HIGH_SPEED;
		buf[0] = i;
		buf[1] = i >> 8;
		i = 0;
		if (v & XHCI_PS_CSC)	i |= XHCI_RH_STAT_CONNECTION;
		if (v & XHCI_PS_PEC)	i |= XHCI_RH_STAT_ENABLE;
		if (v & XHCI_PS_OCC)	i |= XHCI_RH_STAT_OVERCURRENT;
		if (v & XHCI_PS_PRC)	i |= XHCI_RH_STAT_RESET;
		buf[2] = i;
		buf[3] = i >> 8;
		len = 4;
		break;
	case XHCI_RH_PORT_OUT | USB_REQ_SET_FEATURE:
		v &= ~XHCI_PS_CLEAR;
		switch (value) {
		case XHCI_RH_FEAT_RESET:
			/* the stack's hub code waits for the end of it */
			xhci_op_write_4(sc, port, v | XHCI_PS_PR);
			break;
		case XHCI_RH_FEAT_POWER:
			xhci_op_write_4(sc, port, v | XHCI_PS_PP);
			break;
		default:
			break;
		}
		break;
	case XHCI_RH_PORT_OUT | USB_REQ_CLEAR_FEATURE:
		v &= ~XHCI_PS_CLEAR;
		switch (value) {
		case XHCI_RH_FEAT_ENABLE:
			/* a 1 written to this bit disables the port */
			xhci_op_write_4(sc, port, v | XHCI_PS_PED);
			break;
		case XHCI_RH_FEAT_POWER:
			xhci_op_write_4(sc, port, v & ~XHCI_PS_PP);
			break;
		case XHCI_RH_FEAT_C_CONNECTION:
			xhci_op_write_4(sc, port, v | XHCI_PS_CSC);
			break;
		case XHCI_RH_FEAT_C_ENABLE:
			xhci_op_write_4(sc, port, v | XHCI_PS_PEC);
			break;
		case XHCI_RH_FEAT_C_OVER_CURRENT:
			xhci_op_write_4(sc, port, v | XHCI_PS_OCC);
			break;
		case XHCI_RH_FEAT_C_RESET:
			xhci_op_write_4(sc, port, v | XHCI_PS_PRC);
			break;
		default:
			break;
		}
		break;
	default:
		status = -EPIPE;
		break;
	}

	mutex_exit(&sc->sc_rhlock);

	if (src != NULL) {
		if (len > wlen)
			len = wlen;
		memcpy(buf, src, len);
	}
	xhci_packet_done(urb, status, status != 0 ? 0 : len);
	return 0;
}

/*
 * A new device: the controller gives it its address. The stack's own
 * number for the device stays what the stack chose; the controller's is
 * in the slot.
 */
static int
xhci_bus_address_device(USB_device_s *dev)
{
	struct xhci_softc * const sc = xhci_bus2sc(dev->psBus);
	USB_device_s * const rh = dev->psBus->psRootHUB;
	struct xhci_slot *xs;
	USB_device_s *d;
	u_int ports[6];
	u_int depth = 0;
	u_int k;
	uint32_t route = 0;
	uint32_t *cp;
	uint32_t v;
	uint8_t slot;
	u_int port;
	u_int xspeed;
	u_int mps;
	usbd_status err;

	if (dev == rh)
		return 0;

	/* the ports from the device up to the root hub */
	for (d = dev; d != rh; d = d->psParent) {
		USB_device_s * const hub = d->psParent;
		int i;

		if (hub == NULL || depth == __arraycount(ports))
			return -ENODEV;
		for (i = 0; i < hub->nMaxChild && i < 16; i++) {
			if (hub->psChildren[i] == d)
				break;
		}
		if (i == hub->nMaxChild || i == 16)
			return -ENODEV;
		ports[depth++] = i + 1;
	}
	port = ports[depth - 1];
	if (port > sc->sc_rhports)
		return -ENODEV;
	/* 4.3.3: the port on each hub below the root hub, the nearest first */
	for (k = 0; k + 1 < depth; k++)
		route |= (ports[depth - 2 - k] > 15 ? 15 : ports[depth - 2 - k]) << (k * 4);

	if (dev->psParent == rh) {
		/* the port knows the device's speed: the stack takes it from here */
		v = xhci_op_read_4(sc, XHCI_PORTSC(port));
		xspeed = XHCI_PS_SPEED_GET(v);
		switch (xspeed) {
		case XHCI_PS_SPEED_SS:
			dev->eSpeed = USB_SPEED_SUPER;
			break;
		case XHCI_PS_SPEED_HS:
			dev->eSpeed = USB_SPEED_HIGH;
			break;
		case XHCI_PS_SPEED_FS:
			dev->eSpeed = USB_SPEED_FULL;
			break;
		case XHCI_PS_SPEED_LS:
			dev->eSpeed = USB_SPEED_LOW;
			break;
		default:
			printk("usb_xhci: port %u: a device at an unknown speed\n", port);
			return -ENODEV;
		}
	} else {
		/* behind a hub: the stack's hub code found the speed */
		switch (dev->eSpeed) {
		case USB_SPEED_SUPER:
			xspeed = XHCI_PS_SPEED_SS;
			break;
		case USB_SPEED_HIGH:
			xspeed = XHCI_PS_SPEED_HS;
			break;
		case USB_SPEED_LOW:
			xspeed = XHCI_PS_SPEED_LS;
			break;
		default:
			xspeed = XHCI_PS_SPEED_FS;
			break;
		}
	}
	mps = xspeed == XHCI_PS_SPEED_SS ? 512 : xspeed == XHCI_PS_SPEED_HS ? 64 : 8;

	err = xhci_enable_slot(sc, &slot);
	if (err != USBD_NORMAL_COMPLETION)
		return -EIO;
	xs = &sc->sc_slots[slot];
	err = xhci_init_slot(sc, slot);
	if (err == USBD_NORMAL_COMPLETION)
		err = xhci_ring_init(sc, &xs->xs_xr[XHCI_DCI_EP_CONTROL],
		    XHCI_TRANSFER_RING_TRBS, XHCI_TRB_ALIGN);
	if (err != USBD_NORMAL_COMPLETION)
		goto bad;

	/* 4.8.2, 6.2.3.2: the slot and the control endpoint */
	cp = xhci_slot_get_icv(sc, xs, XHCI_ICI_INPUT_CONTROL);
	cp[0] = htole32(0);
	cp[1] = htole32(XHCI_INCTX_1_ADD_MASK(XHCI_DCI_SLOT) |
	    XHCI_INCTX_1_ADD_MASK(XHCI_DCI_EP_CONTROL));

	cp = xhci_slot_get_icv(sc, xs, xhci_dci_to_ici(XHCI_DCI_SLOT));
	cp[0] = htole32(XHCI_SCTX_0_CTX_NUM_SET(XHCI_DCI_EP_CONTROL) |
	    XHCI_SCTX_0_SPEED_SET(xspeed) | XHCI_SCTX_0_ROUTE_SET(route));
	cp[1] = htole32(XHCI_SCTX_1_RH_PORT_SET(port));
	v = XHCI_SCTX_2_IRQ_TARGET_SET(0);
	/* a low or full speed device behind a USB 2 hub: that hub's TT */
	if ((xspeed == XHCI_PS_SPEED_LS || xspeed == XHCI_PS_SPEED_FS) &&
	    dev->psTT != NULL && dev->psTT->pHCPrivate != NULL)
		v |= XHCI_SCTX_2_TT_HUB_SID_SET(
		    ((struct xhci_slot *)dev->psTT->pHCPrivate)->xs_idx) |
		    XHCI_SCTX_2_TT_PORT_NUM_SET(dev->nTTPort);
	cp[2] = htole32(v);
	cp[3] = htole32(0);

	cp = xhci_slot_get_icv(sc, xs, xhci_dci_to_ici(XHCI_DCI_EP_CONTROL));
	cp[0] = htole32(0);
	cp[1] = htole32(XHCI_EPCTX_1_EPTYPE_SET(4) |	/* control */
	    XHCI_EPCTX_1_CERR_SET(3) |
	    XHCI_EPCTX_1_MAXP_SIZE_SET(mps));
	*(uint64_t *)(&cp[2]) = htole64(
	    xhci_ring_trbp(xs->xs_xr[XHCI_DCI_EP_CONTROL], 0) |
	    XHCI_EPCTX_2_DCS_SET(1));
	cp[4] = htole32(XHCI_EPCTX_4_AVG_TRB_LEN_SET(8));
	usb_syncmem(&xs->xs_ic_dma, 0, sc->sc_pgsz, BUS_DMASYNC_PREWRITE);

	xhci_set_dcba(sc, DMAADDR(&xs->xs_dc_dma, 0), slot);
	err = xhci_address_device(sc, xhci_slot_get_icp(sc, xs, 0), slot,
	    false);
	if (err != USBD_NORMAL_COMPLETION)
		goto bad;

	xs->xs_ep0_mps = mps;
	dev->pHCPrivate = xs;
	kerndbg(KERN_DEBUG, "usb_xhci: port %u: device in slot %u\n", port,
	    slot);
	return 0;

bad:
	mutex_enter(&sc->sc_lock);
	xhci_disable_slot(sc, slot);
	mutex_exit(&sc->sc_lock);
	return -EIO;
}

/*
 * Transfers to devices.
 *
 * Each packet of the stack on its way is a TD on its endpoint's ring.
 * The TDs of one ring are kept in order in xs_td[dci]; every TRB of a TD
 * has the TD as its cookie. Commands (stopping, resetting an endpoint)
 * are only sent from the thread of a caller, never from the deferred
 * work that reads the event ring, as that thread is the one that sees
 * the commands complete.
 */

#define XHCI_TD_MAX_SEGS	64

struct xhci_td {
	struct xhci_td *td_next;	/* the next TD on the same ring */
	USB_packet_s *td_urb;
	u_int td_dci;
	u_int td_last;			/* ring index of its last TRB */
	u_int td_ntrb;			/* TRBs it takes on the ring */
	int td_len;			/* bytes of data */
	int td_actual;			/* set by a short packet, else -1 */
	bool td_completing;		/* its packet's completion runs */
	bool td_cancelled;		/* cancelled while it ran */
	DMAMap_s *td_map;
};

static const DMALimits_s xhci_dma_limits = {
	.dl_nMaxAddress = 0xffffffffULL,
	.dl_nMaxSegSize = 0x10000,
	.dl_nBoundary = 0x10000,
	.dl_nMaxSegs = XHCI_TD_MAX_SEGS,
};

static u_int
xhci_pipe2dci(unsigned int pipe)
{
	if (usb_pipecontrol(pipe))
		return XHCI_DCI_EP_CONTROL;
	return usb_pipeendpoint(pipe) * 2 + usb_pipein(pipe);
}

static inline u_int
xhci_ring_next(const struct xhci_ring * const xr, u_int idx)
{
	/* the last entry of a ring is the link back to its start */
	return idx + 1 >= xr->xr_ntrb - 1 ? 0 : idx + 1;
}

/* Put a TD on its ring. Called with sc_lock held. */
static int
xhci_td_put(struct xhci_softc * const sc, struct xhci_slot * const xs,
    struct xhci_td * const td)
{
	USB_packet_s * const urb = td->td_urb;
	struct xhci_ring * const xr = xs->xs_xr[td->td_dci];
	struct xhci_soft_trb trbs[XHCI_TD_MAX_SEGS + 2];
	const bool control = usb_pipecontrol(urb->nPipe);
	const int nsegs = td->td_map != NULL ? td->td_map->dm_nSegs : 0;
	const u_int mps = usb_maxpacket(urb->psDevice, urb->nPipe,
	    usb_pipeout(urb->nPipe));
	struct xhci_td *t;
	bool isread;
	u_int busy = 0;
	int remaining = td->td_len;
	int n = 0;
	int k;

	if (control)
		isread = (urb->pSetupPacket[0] & USB_DIR_IN) != 0;
	else
		isread = usb_pipein(urb->nPipe);

	if (control) {
		uint64_t setup;

		memcpy(&setup, urb->pSetupPacket, sizeof(setup));
		trbs[n].trb_0 = setup;
		trbs[n].trb_2 = XHCI_TRB_2_IRQ_SET(0) | XHCI_TRB_2_BYTES_SET(8);
		trbs[n].trb_3 = (td->td_len == 0 ? XHCI_TRB_3_TRT_NONE :
		    (isread ? XHCI_TRB_3_TRT_IN : XHCI_TRB_3_TRT_OUT)) |
		    XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_SETUP_STAGE) |
		    XHCI_TRB_3_IDT_BIT;
		n++;
	}

	for (k = 0; k < nsegs; k++) {
		const DMASegment_s * const seg = &td->td_map->dm_asSegs[k];
		const bool last = k == nsegs - 1;
		u_int tdsz;

		remaining -= seg->ds_nSize;
		tdsz = mps != 0 ? howmany(remaining, mps) : 0;
		if (tdsz > 31)
			tdsz = 31;
		trbs[n].trb_0 = seg->ds_nAddress;
		trbs[n].trb_2 = XHCI_TRB_2_IRQ_SET(0) |
		    XHCI_TRB_2_TDSZ_SET(tdsz) |
		    XHCI_TRB_2_BYTES_SET(seg->ds_nSize);
		trbs[n].trb_3 = (isread ? XHCI_TRB_3_ISP_BIT : 0) |
		    (last ? 0 : XHCI_TRB_3_CHAIN_BIT) |
		    (last && !control ? XHCI_TRB_3_IOC_BIT : 0);
		if (control && k == 0)
			trbs[n].trb_3 |= XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_DATA_STAGE) |
			    (isread ? XHCI_TRB_3_DIR_IN : 0);
		else
			trbs[n].trb_3 |= XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_NORMAL);
		n++;
	}

	if (control) {
		/* the status stage goes the other way */
		trbs[n].trb_0 = 0;
		trbs[n].trb_2 = XHCI_TRB_2_IRQ_SET(0);
		trbs[n].trb_3 = (isread && td->td_len > 0 ? 0 : XHCI_TRB_3_DIR_IN) |
		    XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_STATUS_STAGE) |
		    XHCI_TRB_3_IOC_BIT;
		n++;
	} else if (nsegs == 0) {
		/* a transfer without data */
		trbs[n].trb_0 = 0;
		trbs[n].trb_2 = XHCI_TRB_2_IRQ_SET(0);
		trbs[n].trb_3 = XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_NORMAL) |
		    XHCI_TRB_3_IOC_BIT;
		n++;
	}

	/* room on the ring: what is there, this TD, and a link */
	for (t = xs->xs_td[td->td_dci]; t != NULL; t = t->td_next) {
		if (t != td)
			busy += t->td_ntrb;
	}
	if (busy + n + 2 >= xr->xr_ntrb)
		return -EBUSY;

	if (td->td_map != NULL)
		sync_dma_map(td->td_map, isread ? DMA_BEFORE_READ : DMA_BEFORE_WRITE);

	td->td_ntrb = n + (xr->xr_ep + n >= xr->xr_ntrb - 1 ? 1 : 0);
	td->td_actual = -1;
	xhci_ring_put(sc, xr, td, trbs, n);
	td->td_last = xr->xr_ep == 0 ? xr->xr_ntrb - 2 : xr->xr_ep - 1;
	return 0;
}

/* Take a TD off its ring's list and clear its cookies. sc_lock held. */
static void
xhci_td_unlink(struct xhci_slot * const xs, struct xhci_td * const td)
{
	struct xhci_ring * const xr = xs->xs_xr[td->td_dci];
	struct xhci_td **tp;
	u_int i;

	for (tp = &xs->xs_td[td->td_dci]; *tp != NULL; tp = &(*tp)->td_next) {
		if (*tp == td) {
			*tp = td->td_next;
			break;
		}
	}
	td->td_next = NULL;
	if (xr != NULL) {
		for (i = 0; i < xr->xr_ntrb; i++) {
			if (xr->xr_cookies[i] == td)
				xr->xr_cookies[i] = NULL;
		}
	}
}

static void
xhci_td_free(struct xhci_td * const td)
{
	if (td->td_map != NULL) {
		unload_dma_map(td->td_map);
		delete_dma_map(td->td_map);
	}
	kfree(td);
}

/*
 * A TD is done: hand its packet back. An interrupt packet goes on its
 * ring again, as the stack's other controller drivers do. Called with
 * sc_lock held, which is let go while the completion runs.
 */
static void
xhci_td_done(struct xhci_softc * const sc, struct xhci_slot * const xs,
    struct xhci_td * const td, int status)
{
	USB_packet_s * const urb = td->td_urb;
	const bool isread = usb_pipecontrol(urb->nPipe) ?
	    (urb->pSetupPacket[0] & USB_DIR_IN) != 0 : usb_pipein(urb->nPipe);
	const bool isint = usb_pipeint(urb->nPipe);
	const u_int slot = xs->xs_idx;

	xhci_td_unlink(xs, td);
	if (td->td_map != NULL)
		sync_dma_map(td->td_map, isread ? DMA_AFTER_READ : DMA_AFTER_WRITE);

	urb->nStatus = status;
	urb->nActualLength = status == 0 ?
	    (td->td_actual >= 0 ? td->td_actual : td->td_len) : 0;

	/*
	 * The owner of a packet other than an interrupt one may free it in
	 * its completion, so such a packet is not touched after that.
	 */
	if (!isint)
		urb->pHCPrivate = NULL;
	td->td_completing = true;
	mutex_exit(&sc->sc_lock);
	if (urb->pComplete != NULL)
		urb->pComplete(urb);
	mutex_enter(&sc->sc_lock);
	td->td_completing = false;

	if (isint && status == 0 && !td->td_cancelled &&
	    !sc->sc_dying && sc->sc_slots[slot].xs_idx == slot &&
	    xs->xs_xr[td->td_dci] != NULL) {
		struct xhci_td **tp = &xs->xs_td[td->td_dci];

		urb->nStatus = -EINPROGRESS;
		urb->nActualLength = 0;
		while (*tp != NULL)
			tp = &(*tp)->td_next;
		*tp = td;
		if (xhci_td_put(sc, xs, td) == 0) {
			xhci_db_write_4(sc, XHCI_DOORBELL(slot), td->td_dci);
			return;
		}
		xhci_td_unlink(xs, td);
	}
	if (isint)
		urb->pHCPrivate = NULL;
	xhci_td_free(td);
}

/* A transfer event. Called with sc_lock held. */
static void
xhci_xfer_event(struct xhci_softc * const sc, const struct xhci_trb * const trb)
{
	const uint64_t trb_0 = le64toh(trb->trb_0);
	const uint32_t trb_2 = le32toh(trb->trb_2);
	const uint32_t trb_3 = le32toh(trb->trb_3);
	const u_int slot = XHCI_TRB_3_SLOT_GET(trb_3);
	const u_int dci = XHCI_TRB_3_EP_GET(trb_3);
	struct xhci_slot *xs;
	struct xhci_ring *xr;
	struct xhci_td *td;
	int status;
	int idx;
	u_int i;

	if (slot == 0 || slot > sc->sc_maxslots || dci < 1 || dci > XHCI_MAX_DCI)
		return;
	xs = &sc->sc_slots[slot];
	xr = xs->xs_xr[dci];
	if (xs->xs_idx == 0 || xr == NULL || (trb_3 & XHCI_TRB_3_ED_BIT) != 0)
		return;
	if (xhci_trb_get_idx(xr, trb_0, &idx))
		return;
	td = xr->xr_cookies[idx];
	if (td == NULL)
		return;

	switch (XHCI_TRB_2_ERROR_GET(trb_2)) {
	case XHCI_TRB_ERROR_SUCCESS:
		if ((u_int)idx != td->td_last)
			return;
		status = 0;
		break;
	case XHCI_TRB_ERROR_SHORT_PKT:
		/* what came: all but the rest of this TRB and those after it */
		td->td_actual = td->td_len - XHCI_TRB_2_REM_GET(trb_2);
		for (i = xhci_ring_next(xr, idx); xr->xr_cookies[i] == td &&
		    XHCI_TRB_3_TYPE_GET(le32toh(xr->xr_trb[i].trb_3)) ==
		    XHCI_TRB_TYPE_NORMAL; i = xhci_ring_next(xr, i))
			td->td_actual -= XHCI_TRB_2_BYTES_GET(le32toh(xr->xr_trb[i].trb_2));
		if (td->td_actual < 0)
			td->td_actual = 0;
		/* a control transfer still has its status stage to go */
		if ((u_int)idx != td->td_last && usb_pipecontrol(td->td_urb->nPipe))
			return;
		status = 0;
		break;
	case XHCI_TRB_ERROR_STOPPED:
	case XHCI_TRB_ERROR_STOPPED_SHORT:
	case XHCI_TRB_ERROR_LENGTH:
		/* the endpoint was stopped to cancel: the canceller sees to it */
		return;
	case XHCI_TRB_ERROR_STALL:
		xr->is_halted = true;
		status = -EPIPE;
		break;
	default:
		xr->is_halted = true;
		status = -EIO;
		break;
	}
	xhci_td_done(sc, xs, td, status);
}

static usbd_status
xhci_ep_command(struct xhci_softc * const sc, u_int slot, u_int dci,
    u_int type)
{
	struct xhci_soft_trb trb;

	trb.trb_0 = 0;
	trb.trb_2 = 0;
	trb.trb_3 = XHCI_TRB_3_SLOT_SET(slot) | XHCI_TRB_3_EP_SET(dci) |
	    XHCI_TRB_3_TYPE_SET(type);
	return xhci_do_command_locked(sc, &trb, USBD_DEFAULT_TIMEOUT);
}

/*
 * Start an endpoint's ring afresh: halted or stopped, it is reset to
 * its start and the TDs still listed for it go on again, in order.
 * Called with sc_lock held, from a caller's thread.
 */
static void
xhci_ep_restart(struct xhci_softc * const sc, struct xhci_slot * const xs,
    u_int dci)
{
	struct xhci_ring * const xr = xs->xs_xr[dci];
	struct xhci_soft_trb trb;
	struct xhci_td *td, *next;

	if (xr->is_halted) {
		xhci_ep_command(sc, xs->xs_idx, dci, XHCI_TRB_TYPE_RESET_EP);
		xr->is_halted = false;
	}

	xhci_host_dequeue(xr);
	trb.trb_0 = xhci_ring_trbp(xr, 0) | XHCI_EPCTX_2_DCS_SET(1);
	trb.trb_2 = 0;
	trb.trb_3 = XHCI_TRB_3_SLOT_SET(xs->xs_idx) | XHCI_TRB_3_EP_SET(dci) |
	    XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_SET_TR_DEQUEUE);
	xhci_do_command_locked(sc, &trb, USBD_DEFAULT_TIMEOUT);

	for (td = xs->xs_td[dci]; td != NULL; td = next) {
		next = td->td_next;
		if (xhci_td_put(sc, xs, td) != 0) {
			/* cannot happen: the ring is empty and they fitted before */
			xhci_td_done(sc, xs, td, -EIO);
		}
	}
	if (xs->xs_td[dci] != NULL)
		xhci_db_write_4(sc, XHCI_DOORBELL(xs->xs_idx), dci);
}

static int
xhci_device_submit(struct xhci_softc * const sc, USB_packet_s *urb)
{
	USB_device_s * const dev = urb->psDevice;
	struct xhci_slot * const xs = dev->pHCPrivate;
	const u_int dci = xhci_pipe2dci(urb->nPipe);
	struct xhci_td *td;
	struct xhci_td **tp;
	int len;
	int err;

	if (xs == NULL)
		return -ENODEV;
	if (usb_pipeisoc(urb->nPipe))
		return -ENOSYS;
	if (xs->xs_xr[dci] == NULL)
		return -EINVAL;

	if (usb_pipecontrol(urb->nPipe)) {
		const USB_request_s * const req = (USB_request_s *)urb->pSetupPacket;

		len = req->nLength;
		if (len > urb->nBufferLength)
			return -EINVAL;
		/* the device has said how large its control packets are */
		if (dev->nMaxPacketOut[0] >= 8 &&
		    (u_int)dev->nMaxPacketOut[0] != xs->xs_ep0_mps) {
			if (xhci_update_ep0_mps(sc, xs, dev->nMaxPacketOut[0]) !=
			    USBD_NORMAL_COMPLETION)
				return -EIO;
			xs->xs_ep0_mps = dev->nMaxPacketOut[0];
		}
	} else
		len = urb->nBufferLength;

	td = kmalloc(sizeof(*td), MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAIL);
	if (td == NULL)
		return -ENOMEM;
	td->td_urb = urb;
	td->td_dci = dci;
	td->td_len = len;
	if (len > 0) {
		td->td_map = create_dma_map(&xhci_dma_limits);
		if (td->td_map == NULL) {
			kfree(td);
			return -ENOMEM;
		}
		if (load_dma_map(td->td_map, urb->pBuffer, len) != 0) {
			xhci_td_free(td);
			return -EINVAL;
		}
	}

	mutex_enter(&sc->sc_lock);
	if (sc->sc_dying || dev->pHCPrivate != xs || xs->xs_xr[dci] == NULL) {
		mutex_exit(&sc->sc_lock);
		xhci_td_free(td);
		return -ENODEV;
	}
	urb->nStatus = -EINPROGRESS;
	urb->nActualLength = 0;
	urb->pHCPrivate = td;
	for (tp = &xs->xs_td[dci]; *tp != NULL; tp = &(*tp)->td_next)
		;
	*tp = td;
	/* a halted endpoint starts again with this TD */
	if (xs->xs_xr[dci]->is_halted) {
		xhci_ep_restart(sc, xs, dci);
		mutex_exit(&sc->sc_lock);
		return 0;
	}
	err = xhci_td_put(sc, xs, td);
	if (err != 0) {
		xhci_td_unlink(xs, td);
		urb->pHCPrivate = NULL;
		mutex_exit(&sc->sc_lock);
		xhci_td_free(td);
		return err;
	}
	xhci_db_write_4(sc, XHCI_DOORBELL(xs->xs_idx), dci);
	mutex_exit(&sc->sc_lock);
	return 0;
}

/* Cancel a packet: it completes with -ENOENT before this returns. */
static int
xhci_device_cancel(struct xhci_softc * const sc, USB_packet_s *urb)
{
	struct xhci_slot * const xs = urb->psDevice->pHCPrivate;
	struct xhci_td *td;
	u_int dci;

	mutex_enter(&sc->sc_lock);
	td = urb->pHCPrivate;
	if (td == NULL || xs == NULL) {
		mutex_exit(&sc->sc_lock);
		return -EINVAL;
	}
	if (td->td_completing) {
		/* asked from its own completion: it is not put on again */
		td->td_cancelled = true;
		mutex_exit(&sc->sc_lock);
		return 0;
	}
	dci = td->td_dci;
	if (!xs->xs_xr[dci]->is_halted)
		xhci_ep_command(sc, xs->xs_idx, dci, XHCI_TRB_TYPE_STOP_EP);
	if (urb->pHCPrivate == td) {
		td->td_cancelled = true;
		xhci_td_unlink(xs, td);
		/* the rest of the endpoint's TDs go on from the start */
		xhci_ep_restart(sc, xs, dci);
		urb->nStatus = -ENOENT;
		urb->nActualLength = 0;
		urb->pHCPrivate = NULL;
		mutex_exit(&sc->sc_lock);
		if (urb->pComplete != NULL)
			urb->pComplete(urb);
		xhci_td_free(td);
		return 0;
	}
	/* it completed while the endpoint was stopped: let the rest go on */
	if (xs->xs_td[dci] != NULL)
		xhci_db_write_4(sc, XHCI_DOORBELL(xs->xs_idx), dci);
	mutex_exit(&sc->sc_lock);
	return 0;
}

/* The device is gone: what it still had on its way completes. sc_lock held. */
static void
xhci_slot_flush(struct xhci_softc * const sc, struct xhci_slot * const xs,
    u_int dci)
{
	struct xhci_td *td;

	while ((td = xs->xs_td[dci]) != NULL) {
		td->td_cancelled = true;
		xhci_td_done(sc, xs, td, -ESHUTDOWN);
	}
}

/* A USB 3 endpoint is followed by its companion descriptor: its bursts */
static void
xhci_bus_companion(const USB_desc_endpoint_s *ep, u_int mps, u_int *maxb,
    u_int *esit)
{
	const uint8_t *p = ep->pExtra;
	int n = ep->nExtraLen;

	while (p != NULL && n >= 2 && p[0] >= 2 && p[0] <= n) {
		if (p[1] == 0x30 && p[0] >= 6) {
			*maxb = p[2] > 15 ? 15 : p[2];
			*esit = p[4] | (p[5] << 8);
			if (*esit == 0)
				*esit = mps * (*maxb + 1);
			return;
		}
		n -= p[0];
		p += p[0];
	}
}

static u_int
xhci_bus_ival(const USB_device_s *dev, const USB_desc_endpoint_s *ep)
{
	u_int iv = ep->nInterval;
	u_int e = 3;

	if (dev->eSpeed == USB_SPEED_HIGH || dev->eSpeed == USB_SPEED_SUPER) {
		/* 2^(bInterval - 1) microframes */
		if (iv < 1)
			iv = 1;
		if (iv > 16)
			iv = 16;
		return iv - 1;
	}
	/* bInterval frames, rounded down to a power of 2, in microframes */
	while (e < 10 && (1U << (e - 2)) <= iv)
		e++;
	return e;
}

/*
 * The stack has selected a configuration or an alternate setting: tell
 * the controller about the endpoints that are now in use.
 */
static int
xhci_bus_configure_device(USB_device_s *dev)
{
	struct xhci_softc * const sc = xhci_bus2sc(dev->psBus);
	struct xhci_slot * const xs = dev->pHCPrivate;
	USB_desc_config_s * const conf = dev->psActConfig;
	struct xhci_ring *rings[XHCI_MAX_DCI + 1];
	uint32_t add = XHCI_INCTX_1_ADD_MASK(XHCI_DCI_SLOT);
	uint32_t drop = 0;
	u_int maxdci = XHCI_DCI_EP_CONTROL;
	struct xhci_soft_trb trb;
	uint32_t *cp;
	uint32_t slot0;
	usbd_status err;
	u_int dci;
	int i, j;

	if (xs == NULL)
		return 0;	/* the root hub */

	memset(rings, 0, sizeof(rings));
	for (dci = 2; dci <= XHCI_MAX_DCI; dci++) {
		if (xs->xs_xr[dci] != NULL)
			drop |= XHCI_INCTX_0_DROP_MASK(dci);
	}

	cp = xhci_slot_get_icv(sc, xs, XHCI_ICI_INPUT_CONTROL);
	for (i = 0; conf != NULL && i < conf->nNumInterfaces; i++) {
		const USB_interface_s * const ifc = &conf->psInterface[i];
		const USB_desc_interface_s *set;

		if (ifc->psSetting == NULL || ifc->nActSetting >= ifc->nNumSetting)
			continue;
		set = &ifc->psSetting[ifc->nActSetting];
		for (j = 0; j < set->nNumEndpoints; j++) {
			const USB_desc_endpoint_s * const ep = &set->psEndpoint[j];
			const u_int type = ep->nMAttributes & 3;
			const u_int mps = ep->nMaxPacketSize & 0x7ff;
			const u_int burst = (ep->nMaxPacketSize >> 11) & 3;
			u_int eptype;
			u_int maxb = 0;
			u_int esit = mps * (burst + 1);

			dci = (ep->nEndpointAddress & 0xf) * 2 +
			    ((ep->nEndpointAddress & USB_DIR_IN) ? 1 : 0);
			if (dci < 2 || dci > XHCI_MAX_DCI || rings[dci] != NULL)
				continue;
			switch (type) {
			case 2:		/* bulk */
				eptype = (dci & 1) ? 6 : 2;
				break;
			case 3:		/* interrupt */
				eptype = (dci & 1) ? 7 : 3;
				break;
			default:	/* isochronous, control: not yet */
				continue;
			}
			if (type == 3 && dev->eSpeed == USB_SPEED_HIGH)
				maxb = burst;
			if (dev->eSpeed == USB_SPEED_SUPER) {
				esit = mps;
				xhci_bus_companion(ep, mps, &maxb, &esit);
			}
			if (xhci_ring_init(sc, &rings[dci], XHCI_TRANSFER_RING_TRBS,
			    XHCI_TRB_ALIGN) != USBD_NORMAL_COMPLETION) {
				err = USBD_NOMEM;
				goto bad;
			}
			add |= XHCI_INCTX_1_ADD_MASK(dci);
			if (dci > maxdci)
				maxdci = dci;

			cp = xhci_slot_get_icv(sc, xs, xhci_dci_to_ici(dci));
			memset(cp, 0, sc->sc_ctxsz);
			cp[0] = htole32(type == 3 ?
			    XHCI_EPCTX_0_IVAL_SET(xhci_bus_ival(dev, ep)) : 0);
			cp[1] = htole32(XHCI_EPCTX_1_EPTYPE_SET(eptype) |
			    XHCI_EPCTX_1_CERR_SET(3) |
			    XHCI_EPCTX_1_MAXP_SIZE_SET(mps) |
			    XHCI_EPCTX_1_MAXB_SET(maxb));
			*(uint64_t *)(&cp[2]) = htole64(xhci_ring_trbp(rings[dci], 0) |
			    XHCI_EPCTX_2_DCS_SET(1));
			cp[4] = htole32(type == 3 ?
			    XHCI_EPCTX_4_AVG_TRB_LEN_SET(mps) |
			    XHCI_EPCTX_4_MAX_ESIT_PAYLOAD_SET(esit) :
			    XHCI_EPCTX_4_AVG_TRB_LEN_SET(3072));
		}
	}

	/* the slot: as it was addressed, with its last endpoint */
	cp = xhci_slot_get_icv(sc, xs, xhci_dci_to_ici(XHCI_DCI_SLOT));
	slot0 = le32toh(cp[0]) & ~XHCI_SCTX_0_CTX_NUM_MASK;
	cp[0] = htole32(slot0 | XHCI_SCTX_0_CTX_NUM_SET(maxdci));

	cp = xhci_slot_get_icv(sc, xs, XHCI_ICI_INPUT_CONTROL);
	cp[0] = htole32(drop);
	cp[1] = htole32(add);
	usb_syncmem(&xs->xs_ic_dma, 0, sc->sc_pgsz, BUS_DMASYNC_PREWRITE);

	mutex_enter(&sc->sc_lock);
	for (dci = 2; dci <= XHCI_MAX_DCI; dci++) {
		if (xs->xs_xr[dci] != NULL)
			xhci_slot_flush(sc, xs, dci);
	}
	trb.trb_0 = xhci_slot_get_icp(sc, xs, 0);
	trb.trb_2 = 0;
	trb.trb_3 = XHCI_TRB_3_SLOT_SET(xs->xs_idx) |
	    XHCI_TRB_3_TYPE_SET(XHCI_TRB_TYPE_CONFIGURE_EP);
	err = xhci_do_command_locked(sc, &trb, USBD_DEFAULT_TIMEOUT);
	if (err == USBD_NORMAL_COMPLETION) {
		for (dci = 2; dci <= XHCI_MAX_DCI; dci++) {
			if (xs->xs_xr[dci] != NULL)
				xhci_ring_free(sc, &xs->xs_xr[dci]);
			xs->xs_xr[dci] = rings[dci];
			rings[dci] = NULL;
		}
	}
	mutex_exit(&sc->sc_lock);
	if (err != USBD_NORMAL_COMPLETION)
		goto bad;
	return 0;

bad:
	for (dci = 2; dci <= XHCI_MAX_DCI; dci++) {
		if (rings[dci] != NULL)
			xhci_ring_free(sc, &rings[dci]);
	}
	printk("usb_xhci: slot %u: endpoints not configured (%d)\n", xs->xs_idx,
	    err);
	return -EIO;
}

static int
xhci_bus_add_device(USB_device_s *dev)
{
	dev->pHCPrivate = NULL;
	return 0;
}

static int
xhci_bus_remove_device(USB_device_s *dev)
{
	struct xhci_softc * const sc = xhci_bus2sc(dev->psBus);
	struct xhci_slot * const xs = dev->pHCPrivate;

	u_int dci;

	if (xs != NULL) {
		mutex_enter(&sc->sc_lock);
		dev->pHCPrivate = NULL;
		for (dci = 1; dci <= XHCI_MAX_DCI; dci++)
			xhci_slot_flush(sc, xs, dci);
		xhci_disable_slot(sc, xs->xs_idx);
		mutex_exit(&sc->sc_lock);
	}
	return 0;
}

/* Only isochronous transfers ask, and the driver has none. */
static int
xhci_bus_get_frame_number(USB_device_s *dev)
{
	return 0;
}

static int
xhci_bus_submit_packet(USB_packet_s *urb)
{
	struct xhci_softc * const sc = xhci_bus2sc(urb->psDevice->psBus);

	if (sc->sc_dying)
		return -ENODEV;

	if (urb->psDevice == urb->psDevice->psBus->psRootHUB) {
		if (usb_pipecontrol(urb->nPipe))
			return xhci_rh_control(sc, urb);
		if (usb_pipeint(urb->nPipe))
			return xhci_rh_intr(sc, urb);
		return -EINVAL;
	}

	return xhci_device_submit(sc, urb);
}

static int
xhci_bus_cancel_packet(USB_packet_s *urb)
{
	struct xhci_softc * const sc = xhci_bus2sc(urb->psDevice->psBus);

	mutex_enter(&sc->sc_lock);
	if (urb == sc->sc_rh_packet) {
		sc->sc_rh_packet = NULL;
		mutex_exit(&sc->sc_lock);
		xhci_packet_done(urb, -ENOENT, 0);
		return 0;
	}
	mutex_exit(&sc->sc_lock);
	return xhci_device_cancel(sc, urb);
}

/* The controller runs: show it to the stack as a bus with a root hub. */
int
xhci_bus_attach(struct xhci_softc * const sc)
{
	USB_bus_driver_s *bus;
	USB_device_s *rh;

	sc->sc_rhports = sc->sc_maxports;
	if (sc->sc_rhports > XHCI_RH_MAX_PORTS) {
		printk("usb_xhci: only %d of the controller's %d ports are "
		    "used\n", XHCI_RH_MAX_PORTS, sc->sc_maxports);
		sc->sc_rhports = XHCI_RH_MAX_PORTS;
	}

	bus = g_psBus->alloc_bus();
	if (bus == NULL)
		return -ENOMEM;
	bus->AddDevice = xhci_bus_add_device;
	bus->RemoveDevice = xhci_bus_remove_device;
	bus->GetFrameNumber = xhci_bus_get_frame_number;
	bus->SubmitPacket = xhci_bus_submit_packet;
	bus->CancelPacket = xhci_bus_cancel_packet;
	bus->AddressDevice = xhci_bus_address_device;
	bus->ConfigureDevice = xhci_bus_configure_device;
	bus->pHCPrivate = sc;
	sc->sc_usbbus = bus;
	g_psBus->add_bus(bus);

	rh = g_psBus->alloc_device(NULL, bus);
	if (rh == NULL)
		goto bad;
	bus->psRootHUB = rh;
	g_psBus->connect(rh);
	rh->eSpeed = USB_SPEED_HIGH;
	if (g_psBus->new_device(rh) != 0) {
		bus->psRootHUB = NULL;
		g_psBus->free_device(rh);
		goto bad;
	}
	return 0;

bad:
	g_psBus->remove_bus(bus);
	g_psBus->free_bus(bus);
	sc->sc_usbbus = NULL;
	return -ENODEV;
}

void
xhci_bus_detach(struct xhci_softc * const sc)
{
	USB_bus_driver_s * const bus = sc->sc_usbbus;

	if (bus == NULL)
		return;
	if (bus->psRootHUB != NULL)
		g_psBus->disconnect(&bus->psRootHUB);
	g_psBus->remove_bus(bus);
	g_psBus->free_bus(bus);
	sc->sc_usbbus = NULL;
}
