/*-
 * Copyright (c) 2009-2012 Microsoft Corp.
 * Copyright (c) 2012 NetApp Inc.
 * Copyright (c) 2012 Citrix Inc.
 * Copyright (c) 2016 Mike Belopuhov <mike@esdenera.com>
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice unmodified, this list of conditions, and the following
 *    disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * The OpenBSD port was done under funding by Esdenera Networks GmbH.
 */

#include <posix/errno.h>
#include <kernel/uio.h>
#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/device.h>
#include <kernel/irq.h>
#include <kernel/malloc.h>
#include <kernel/dma_map.h>
#include <kernel/semaphore.h>
#include <kernel/smp.h>
#include <kernel/threads.h>
#include <kernel/bitops.h>
#include <kernel/string.h>
#include <atheos/time.h>
#include <macros.h>

#include "hypervreg.h"
#include "hypervvar.h"
#include "vmbusicreg.h"
#include "vmbusicvar.h"

/* How long the host may take to answer a request */
#define HV_REPLY_TIMEOUT	10000000	/* us */

#define hv_membar_sync()	__sync_synchronize()

struct hv_softc {
	struct hypercall_postmsg_in	*sc_input;	/* in a page of its own */
	uint64_t			 sc_input_pa;

	int				 sc_vector;
	uint32_t			 sc_proto;

	/*
	 * The virtual processor that takes the messages and the events:
	 * the one that the bus was started on.
	 */
	uint32_t			 sc_vcpu;
	struct vmbus_message		*sc_simp;	/* message page */
	struct vmbus_evtflags		*sc_siep;	/* event flags page */

	/* Channel port events page, the half that we write */
	uint32_t			*sc_wevents;
	uint64_t			 sc_wevents_pa;

	/* Monitor pages for parent<->child notifications */
	struct vmbus_mnf		*sc_monitor[2];
	uint64_t			 sc_monitor_pa[2];

	/*
	 * One request at a time, with the messages it is made of, its
	 * answer and sc_input, under sc_cmdlck.
	 */
	sem_id				 sc_cmdlck;
	sem_id				 sc_replied;	/* the answer is there */
	bool				 sc_dead;	/* one never came */
	uint32_t			 sc_handle;

	sem_id				 sc_delivered;	/* all offers came */

	/* What the interrupt uses too, under hv_lock */
	uint32_t			 sc_rsptype;	/* 0: none awaited */
	void				*sc_rsp;
	size_t				 sc_rsplen;
	struct hv_channel		*sc_channels;	/* never removed */
};

static struct hv_softc hv_sc;
static void *hv_hypercall_page;	/* a call leaves no register to find it by */
static SPIN_LOCK(hv_lock, "vmbus_lock");

static int	hv_handle_alloc(struct hv_channel *, void *, uint32_t,
		    uint32_t *);
static int	hv_handle_free(struct hv_channel *, uint32_t);

static const struct {
	const char	*ident;
	struct hv_guid	 guid;
} hv_types[] = {
	{ "network", { { 0x63, 0x51, 0x61, 0xf8, 0x3e, 0xdf, 0xc5, 0x46,
	  0x91, 0x3f, 0xf2, 0xd2, 0xf9, 0x65, 0xed, 0x0e } } },
	{ "ide", { { 0x32, 0x26, 0x41, 0x32, 0xcb, 0x86, 0xa2, 0x44,
	  0x9b, 0x5c, 0x50, 0xd1, 0x41, 0x73, 0x54, 0xf5 } } },
	{ "scsi", { { 0xd9, 0x63, 0x61, 0xba, 0xa1, 0x04, 0x29, 0x4d,
	  0xb6, 0x05, 0x72, 0xe2, 0xff, 0xb1, 0xdc, 0x7f } } },
	{ "shutdown", { { 0x31, 0x60, 0x0b, 0x0e, 0x13, 0x52, 0x34, 0x49,
	  0x81, 0x8b, 0x38, 0xd9, 0x0c, 0xed, 0x39, 0xdb } } },
	{ "timesync", { { 0x30, 0xe6, 0x27, 0x95, 0xae, 0xd0, 0x7b, 0x49,
	  0xad, 0xce, 0xe8, 0x0a, 0xb0, 0x17, 0x5c, 0xaf } } },
	{ "heartbeat", { { 0x39, 0x4f, 0x16, 0x57, 0x15, 0x91, 0x78, 0x4e,
	  0xab, 0x55, 0x38, 0x2f, 0x3b, 0xd5, 0x42, 0x2d } } },
	{ "kvp", { { 0xe7, 0xf4, 0xa0, 0xa9, 0x45, 0x5a, 0x96, 0x4d,
	  0xb8, 0x27, 0x8a, 0x84, 0x1e, 0x8c, 0x03, 0xe6 } } },
	{ "vss", { { 0x29, 0x2e, 0xfa, 0x35, 0x23, 0xea, 0x36, 0x42,
	  0x96, 0xae, 0x3a, 0x6e, 0xba, 0xcb, 0xa4, 0x40 } } },
	{ "dynamic-memory", { { 0xdc, 0x74, 0x50, 0x52, 0x85, 0x89, 0xe2, 0x46,
	  0x80, 0x57, 0xa3, 0x07, 0xdc, 0x18, 0xa5, 0x02 } } },
	{ "mouse", { { 0x9e, 0xb6, 0xa8, 0xcf, 0x4a, 0x5b, 0xc0, 0x4c,
	  0xb9, 0x8b, 0x8b, 0xa1, 0xa1, 0xf3, 0xf9, 0x5a } } },
	{ "keyboard", { { 0x6d, 0xad, 0x12, 0xf9, 0x17, 0x2b, 0xea, 0x48,
	  0xbd, 0x65, 0xf9, 0x27, 0xa6, 0x1c, 0x76, 0x84 } } },
	{ "video", { { 0x02, 0x78, 0x0a, 0xda, 0x77, 0xe3, 0xac, 0x4a,
	  0x8e, 0x77, 0x05, 0x58, 0xeb, 0x10, 0x73, 0xf8 } } },
	{ "fiber-channel", { { 0x4a, 0xcc, 0x9b, 0x2f, 0x69, 0x00, 0xf3, 0x4a,
	  0xb7, 0x6b, 0x6f, 0xd0, 0xbe, 0x52, 0x8c, 0xda } } },
	{ "file-copy", { { 0xe3, 0x4b, 0xd1, 0x34, 0xe4, 0xde, 0xc8, 0x41,
	  0x9a, 0xe7, 0x6b, 0x17, 0x49, 0x77, 0xc1, 0x92 } } },
	{ "pcie-passthrough", { { 0x1d, 0xf6, 0xc4, 0x44, 0x44, 0x44, 0x00, 0x44,
	  0x9d, 0x52, 0x80, 0x2e, 0x27, 0xed, 0xe1, 0x9f } } },
	{ "network-direct", { { 0x3d, 0xaf, 0x2e, 0x8c, 0xa7, 0x32, 0x09, 0x4b,
	  0xab, 0x99, 0xbd, 0x1f, 0x1c, 0x86, 0xb5, 0x01 } } },
	{ "remote-desktop", { { 0xf4, 0xac, 0x6a, 0x27, 0x15, 0xac, 0x6c, 0x42,
	  0x98, 0xdd, 0x75, 0x21, 0xad, 0x3f, 0x01, 0xfe } } },
	{ "avma-1", { { 0x55, 0xb2, 0x87, 0x44, 0x8c, 0xb8, 0x3f, 0x40,
	  0xbb, 0x51, 0xd1, 0xf6, 0x9c, 0xf1, 0x7f, 0x87 } } },
	{ "avma-2", { { 0xf4, 0xba, 0x75, 0x33, 0x15, 0x9e, 0x30, 0x4b,
	  0xb7, 0x65, 0x67, 0xac, 0xb1, 0x0d, 0x60, 0x7b } } },
	{ "avma-3", { { 0xa0, 0x1f, 0x22, 0x99, 0xad, 0x24, 0xe2, 0x11,
	  0xbe, 0x98, 0x00, 0x1a, 0xa0, 0x1b, 0xbf, 0x6e } } },
	{ "avma-4", { { 0x16, 0x57, 0xe6, 0xf8, 0xb3, 0x3c, 0x06, 0x4a,
	  0x9a, 0x60, 0x18, 0x89, 0xc5, 0xcc, 0xca, 0xb5 } } },
};

static inline uint64_t
hv_rdmsr(uint32_t msr)
{
	uint64_t v;

	__asm__ volatile ("rdmsr" : "=A" (v) : "c" (msr));
	return (v);
}

static inline void
hv_wrmsr(uint32_t msr, uint64_t v)
{
	__asm__ volatile ("wrmsr" : : "c" (msr), "A" (v) : "memory");
}

static void
hv_cpuid(uint32_t leaf, uint32_t regs[4])
{
	__asm__ volatile ("cpuid" : "=a" (regs[0]), "=b" (regs[1]),
	    "=c" (regs[2]), "=d" (regs[3]) : "a" (leaf), "c" (0));
}

/* Whether this is a virtual machine of Hyper-V, with what the bus needs */
static bool
hv_detect(void)
{
	const uint32_t needed = CPUID_HV_MSR_HYPERCALL | CPUID_HV_MSR_SYNIC |
	    CPUID_HV_MSR_VP_INDEX;
	uint32_t regs[4];

	hv_cpuid(1, regs);
	if (!(regs[2] & (1U << 31)))	/* no hypervisor */
		return (false);
	hv_cpuid(CPUID_LEAF_HV_MAXLEAF, regs);
	if (regs[0] < CPUID_LEAF_HV_LIMITS)
		return (false);
	hv_cpuid(CPUID_LEAF_HV_INTERFACE, regs);
	if (regs[0] != CPUID_HV_IFACE_HYPERV)
		return (false);
	hv_cpuid(CPUID_LEAF_HV_FEATURES, regs);
	return ((regs[0] & needed) == needed);
}

static int
hv_init_hypercall(struct hv_softc *sc)
{
	uint64_t pa, msr;

	hv_hypercall_page = alloc_dma_memory(NULL, PAGE_SIZE, PAGE_SIZE, &pa);
	sc->sc_input = alloc_dma_memory(NULL, PAGE_SIZE, PAGE_SIZE,
	    &sc->sc_input_pa);
	if (hv_hypercall_page == NULL || sc->sc_input == NULL)
		return (-ENOMEM);

	/* The host has no type for Syllable: FreeBSD's, and no version */
	hv_wrmsr(MSR_HV_GUEST_OS_ID, MSR_HV_GUESTID_OSTYPE_FREEBSD);

	msr = hv_rdmsr(MSR_HV_HYPERCALL) & MSR_HV_HYPERCALL_RSVD_MASK;
	hv_wrmsr(MSR_HV_HYPERCALL, msr | pa | MSR_HV_HYPERCALL_ENABLE);
	if (!(hv_rdmsr(MSR_HV_HYPERCALL) & MSR_HV_HYPERCALL_ENABLE)) {
		printk("vmbus: failed to set up a hypercall page\n");
		return (-EIO);
	}
	return (0);
}

/* The input is an address, or the input itself for a fast call */
static uint16_t
hv_hypercall(uint32_t control, uint64_t input)
{
	uint32_t status, hi;

	__asm__ volatile ("call *%[page]" :
	    "=a" (status), "=d" (hi) :
	    "a" (control), "d" (0),
	    "b" ((uint32_t)(input >> 32)), "c" ((uint32_t)input),
	    "D" (0), "S" (0), [page] "m" (hv_hypercall_page) :
	    "memory", "cc");

	return ((uint16_t)status);
}

static int
hv_init_synic(struct hv_softc *sc)
{
	uint64_t simp_pa, siep_pa, msr;

	sc->sc_simp = alloc_dma_memory(NULL, PAGE_SIZE, PAGE_SIZE, &simp_pa);
	sc->sc_siep = alloc_dma_memory(NULL, PAGE_SIZE, PAGE_SIZE, &siep_pa);
	if (sc->sc_simp == NULL || sc->sc_siep == NULL)
		return (-ENOMEM);

	/*
	 * Setup the Synic's message page
	 */
	msr = hv_rdmsr(MSR_HV_SIMP) & MSR_HV_SIMP_RSVD_MASK;
	hv_wrmsr(MSR_HV_SIMP, msr | simp_pa | MSR_HV_SIMP_ENABLE);

	/*
	 * Setup the Synic's event page
	 */
	msr = hv_rdmsr(MSR_HV_SIEFP) & MSR_HV_SIEFP_RSVD_MASK;
	hv_wrmsr(MSR_HV_SIEFP, msr | siep_pa | MSR_HV_SIEFP_ENABLE);

	/*
	 * Configure and unmask SINT for message and event flags. The
	 * kernel acknowledges the interrupt, handle_vector().
	 */
	msr = hv_rdmsr(MSR_HV_SINT0 + VMBUS_SINT_MESSAGE) &
	    MSR_HV_SINT_RSVD_MASK;
	hv_wrmsr(MSR_HV_SINT0 + VMBUS_SINT_MESSAGE, msr | sc->sc_vector);

	/* Enable the global synic bit */
	msr = hv_rdmsr(MSR_HV_SCONTROL);
	hv_wrmsr(MSR_HV_SCONTROL, msr | MSR_HV_SCTRL_ENABLE);

	sc->sc_vcpu = hv_rdmsr(MSR_HV_VP_INDEX);
	return (0);
}

/*
 * Posts a message, with sc_cmdlck held. The host may be short of buffers
 * for a moment, of which it does not tell the end.
 */
static int
hv_post(struct hv_softc *sc, const void *data, size_t len)
{
	const int delays[] = { 100, 100, 100, 500, 500, 5000, 5000, 5000 };
	uint16_t status;
	uint32_t i;

	kassertw(len <= HYPERCALL_POSTMSGIN_DSIZE_MAX);

	memset(sc->sc_input, 0, sizeof(*sc->sc_input));
	sc->sc_input->hc_connid = VMBUS_CONNID_MESSAGE;
	sc->sc_input->hc_msgtype = VMBUS_MSGTYPE_CHANNEL;
	sc->sc_input->hc_dsize = len;
	memcpy(sc->sc_input->hc_data, data, len);

	for (i = 0; ; i++) {
		status = hv_hypercall(HYPERCALL_POST_MESSAGE,
		    sc->sc_input_pa);
		if (status == HYPERCALL_STATUS_SUCCESS)
			return (0);
		if (i == __arraycount(delays))
			break;
		snooze(delays[i]);
	}
	printk("vmbus: posting message %u failed with %#x\n",
	    ((const struct vmbus_chanmsg_hdr *)data)->chm_type, status);
	return (-EIO);
}

/* Says which answer is awaited, before the request for it is posted */
static void
hv_expect(struct hv_softc *sc, uint32_t type, void *rsp, size_t rsplen)
{
	uint32_t flags = spinlock_disable(&hv_lock);

	sc->sc_rsptype = type;
	sc->sc_rsp = rsp;
	sc->sc_rsplen = rsplen;
	spinunlock_enable(&hv_lock, flags);
}

static int
hv_reply(struct hv_softc *sc)
{
	if (lock_semaphore(sc->sc_replied, SEM_NOSIG, HV_REPLY_TIMEOUT) == 0)
		return (0);

	/* If it still comes, it must not be taken for another's */
	printk("vmbus: the host does not answer, message %u is missing\n",
	    sc->sc_rsptype);
	hv_expect(sc, 0, NULL, 0);
	sc->sc_dead = true;
	return (-ETIME);
}

/*
 * Sends a request and waits for its answer, which is of type rsptype, or
 * for none when that is 0.
 */
static int
hv_cmd(struct hv_softc *sc, const void *cmd, size_t cmdlen, uint32_t rsptype,
    void *rsp, size_t rsplen)
{
	int rv;

	LOCK(sc->sc_cmdlck);
	if (sc->sc_dead) {
		UNLOCK(sc->sc_cmdlck);
		return (-EIO);
	}
	if (rsptype != 0)
		hv_expect(sc, rsptype, rsp, rsplen);
	rv = hv_post(sc, cmd, cmdlen);
	if (rsptype != 0) {
		if (rv == 0)
			rv = hv_reply(sc);
		else
			hv_expect(sc, 0, NULL, 0);
	}
	UNLOCK(sc->sc_cmdlck);
	return (rv);
}

/* The host offers a channel, at the start or later */
static void
hv_channel_offer(struct hv_softc *sc, const struct vmbus_chanmsg_choffer *co)
{
	struct hv_channel *ch, **pch;
	uint32_t i;

	if (co->chm_subidx != 0)	/* we ask for none */
		return;

	ch = kmalloc(sizeof(*ch), MEMF_KERNEL | MEMF_CLEAR | MEMF_NOBLOCK);
	if (ch == NULL) {
		printk("vmbus: no memory for channel %u\n", co->chm_chanid);
		return;
	}
	ch->ch_state = HV_CHANSTATE_OFFERED;
	ch->ch_id = co->chm_chanid;
	ch->ch_type = co->chm_chtype;
	ch->ch_inst = co->chm_chinst;
	ch->ch_connid = co->chm_connid;
	if (co->chm_flags1 & VMBUS_CHOFFER_FLAG1_HASMNF) {
		ch->ch_mgroup = co->chm_montrig / VMBUS_MONTRIG_LEN;
		ch->ch_mindex = co->chm_montrig % VMBUS_MONTRIG_LEN;
		ch->ch_flags |= CHF_MONITOR;
	}
	ch->ch_ident = "unknown";
	for (i = 0; i < __arraycount(hv_types); i++) {
		if (memcmp(&ch->ch_type, &hv_types[i].guid,
		    sizeof(ch->ch_type)) == 0)
			ch->ch_ident = hv_types[i].ident;
	}

	spinlock(&hv_lock);
	for (pch = &sc->sc_channels; *pch != NULL; pch = &(*pch)->ch_next)
		;
	*pch = ch;
	spinunlock(&hv_lock);

	printk("vmbus: channel %u: %s\n", ch->ch_id, ch->ch_ident);
}

static void
hv_channel_response(struct hv_softc *sc, const struct vmbus_chanmsg_hdr *hdr)
{
	spinlock(&hv_lock);
	if (sc->sc_rsptype != hdr->chm_type) {
		spinunlock(&hv_lock);
		printk("vmbus: unexpected message type %u\n", hdr->chm_type);
		return;
	}
	memcpy(sc->sc_rsp, hdr, sc->sc_rsplen);
	sc->sc_rsptype = 0;
	spinunlock(&hv_lock);
	UNLOCK(sc->sc_replied);
}

static void
hv_message_intr(struct hv_softc *sc)
{
	volatile struct vmbus_message *msg = sc->sc_simp + VMBUS_SINT_MESSAGE;
	const struct vmbus_chanmsg_hdr *hdr;

	while (msg->msg_type != VMBUS_MSGTYPE_NONE) {
		hdr = (const struct vmbus_chanmsg_hdr *)msg->msg_data;
		switch (hdr->chm_type) {
		case VMBUS_CHANMSG_CHOFFER:
			hv_channel_offer(sc,
			    (const struct vmbus_chanmsg_choffer *)hdr);
			break;
		case VMBUS_CHANMSG_CHOFFER_DONE:
			UNLOCK(sc->sc_delivered);
			break;
		case VMBUS_CHANMSG_CHRESCIND:
			printk("vmbus: the host takes away channel %u\n",
			    ((const struct vmbus_chanmsg_chrescind *)hdr)->
			    chm_chanid);
			break;
		default:
			hv_channel_response(sc, hdr);
			break;
		}

		msg->msg_type = VMBUS_MSGTYPE_NONE;
		hv_membar_sync();
		if (msg->msg_flags & VMBUS_MSGFLAG_PENDING)
			hv_wrmsr(MSR_HV_EOM, 0);
	}
}

static void
hv_channel_event(struct hv_softc *sc, uint32_t chanid)
{
	struct hv_channel *ch;

	spinlock(&hv_lock);
	for (ch = sc->sc_channels; ch != NULL; ch = ch->ch_next) {
		if (ch->ch_id == chanid)
			break;
	}
	if (ch != NULL && ch->ch_state == HV_CHANSTATE_OPENED) {
		/* No more until the handler has emptied the ring */
		ch->ch_rrd.rd_ring->br_imask = 1;
		schedule_deferred_work(ch->ch_work);
	}
	spinunlock(&hv_lock);
}

static void
hv_event_intr(struct hv_softc *sc)
{
	struct vmbus_evtflags *evt = sc->sc_siep + VMBUS_SINT_MESSAGE;
	uint32_t pending;
	uint32_t row;
	int bit;

	for (row = 0; row < VMBUS_EVTFLAGS_MAX; row++) {
		if (*(volatile uint32_t *)&evt->evt_flags[row] == 0)
			continue;
		pending = __atomic_exchange_n(&evt->evt_flags[row], 0,
		    __ATOMIC_SEQ_CST);
		while (pending != 0) {
			bit = ffs(pending) - 1;
			pending &= pending - 1;
			hv_channel_event(sc, row * VMBUS_EVTFLAG_LEN + bit);
		}
	}
}

static int
hv_intr(int vector, void *arg, SysCallRegs_s *regs)
{
	struct hv_softc *sc = arg;

	hv_event_intr(sc);
	hv_message_intr(sc);
	return (IRQRET_SCHEDULE);
}

static int
hv_vmbus_connect(struct hv_softc *sc)
{
	/* Older hosts than Windows 8 have another way to tell of events */
	const uint32_t versions[] = {
		VMBUS_VERSION_WIN10, VMBUS_VERSION_WIN8_1, VMBUS_VERSION_WIN8
	};
	struct vmbus_chanmsg_connect cmd;
	struct vmbus_chanmsg_connect_resp rsp;
	uint32_t i;
	int rv;

	sc->sc_wevents = alloc_dma_memory(NULL, PAGE_SIZE, PAGE_SIZE,
	    &sc->sc_wevents_pa);
	for (i = 0; i < 2; i++)
		sc->sc_monitor[i] = alloc_dma_memory(NULL, PAGE_SIZE,
		    PAGE_SIZE, &sc->sc_monitor_pa[i]);
	if (sc->sc_wevents == NULL || sc->sc_monitor[0] == NULL ||
	    sc->sc_monitor[1] == NULL)
		return (-ENOMEM);

	memset(&cmd, 0, sizeof(cmd));
	cmd.chm_hdr.chm_type = VMBUS_CHANMSG_CONNECT;
	cmd.chm_vcpuid = sc->sc_vcpu;
	cmd.chm_evtflags = sc->sc_wevents_pa;
	cmd.chm_mnf1 = sc->sc_monitor_pa[0];
	cmd.chm_mnf2 = sc->sc_monitor_pa[1];

	for (i = 0; i < __arraycount(versions); i++) {
		cmd.chm_ver = versions[i];
		rv = hv_cmd(sc, &cmd, sizeof(cmd), VMBUS_CHANMSG_CONNECT_RESP,
		    &rsp, sizeof(rsp));
		if (rv != 0)
			return (rv);
		if (rsp.chm_done) {
			sc->sc_proto = versions[i];
			sc->sc_handle = VMBUS_GPADL_START;
			return (0);
		}
	}
	printk("vmbus: failed to negotiate protocol version\n");
	return (-EIO);
}

static int
hv_channel_scan(struct hv_softc *sc)
{
	struct vmbus_chanmsg_hdr hdr;
	int rv;

	memset(&hdr, 0, sizeof(hdr));
	hdr.chm_type = VMBUS_CHANMSG_CHREQUEST;

	rv = hv_cmd(sc, &hdr, sizeof(hdr), 0, NULL, 0);
	if (rv == 0)
		rv = lock_semaphore(sc->sc_delivered, SEM_NOSIG,
		    HV_REPLY_TIMEOUT);
	return (rv);
}

/*
 * Undoes what hv_start() did before it failed, on the same processor. The
 * host was not connected, so it uses none of the pages.
 */
static void
hv_stop(struct hv_softc *sc)
{
	void *pages[] = { hv_hypercall_page, sc->sc_input, sc->sc_simp, sc->sc_siep,
	    sc->sc_wevents, sc->sc_monitor[0], sc->sc_monitor[1] };
	uint64_t msr;
	uint32_t i;

	if (sc->sc_vector > 0) {
		msr = hv_rdmsr(MSR_HV_SINT0 + VMBUS_SINT_MESSAGE);
		hv_wrmsr(MSR_HV_SINT0 + VMBUS_SINT_MESSAGE,
		    msr | MSR_HV_SINT_MASKED);
		msr = hv_rdmsr(MSR_HV_SIMP);
		hv_wrmsr(MSR_HV_SIMP, msr & ~MSR_HV_SIMP_ENABLE);
		msr = hv_rdmsr(MSR_HV_SIEFP);
		hv_wrmsr(MSR_HV_SIEFP, msr & ~MSR_HV_SIEFP_ENABLE);
		release_vector(sc->sc_vector);
	}
	msr = hv_rdmsr(MSR_HV_HYPERCALL);
	hv_wrmsr(MSR_HV_HYPERCALL, msr & ~MSR_HV_HYPERCALL_ENABLE);
	hv_wrmsr(MSR_HV_GUEST_OS_ID, 0);

	for (i = 0; i < __arraycount(pages); i++) {
		if (pages[i] != NULL)
			free_dma_memory(pages[i], PAGE_SIZE);
	}
	delete_semaphore(sc->sc_cmdlck);
	delete_semaphore(sc->sc_replied);
	delete_semaphore(sc->sc_delivered);
}

static int
hv_start(struct hv_softc *sc)
{
	int rv;

	sc->sc_cmdlck = create_semaphore("vmbus_cmd", 1, 0);
	sc->sc_replied = create_semaphore("vmbus_reply", 0, 0);
	sc->sc_delivered = create_semaphore("vmbus_offers", 0, 0);

	rv = hv_init_hypercall(sc);
	if (rv != 0)
		return (rv);
	rv = sc->sc_vector = request_vector(hv_intr, sc);
	if (rv < 0) {
		printk("vmbus: no interrupt vector: %d\n", rv);
		return (rv);
	}
	rv = hv_init_synic(sc);
	if (rv != 0)
		return (rv);
	rv = hv_vmbus_connect(sc);
	if (rv != 0)
		return (rv);
	printk("vmbus: Hyper-V, protocol %u.%u\n",
	    VMBUS_VERSION_MAJOR(sc->sc_proto),
	    VMBUS_VERSION_MINOR(sc->sc_proto));
	return (0);
}

struct hv_channel *
hv_get_channel(const char *ident, int n)
{
	struct hv_softc *sc = &hv_sc;
	struct hv_channel *ch;
	uint32_t flags = spinlock_disable(&hv_lock);

	for (ch = sc->sc_channels; ch != NULL; ch = ch->ch_next) {
		if (strcmp(ch->ch_ident, ident) == 0 && n-- == 0)
			break;
	}
	spinunlock_enable(&hv_lock, flags);
	return (ch);
}

static int
hv_channel_ring_create(struct hv_channel *ch, uint32_t buflen)
{
	uint64_t pa;
	int rv;

	buflen = roundup2(buflen, PAGE_SIZE) + sizeof(struct vmbus_bufring);
	ch->ch_ring = alloc_dma_memory(NULL, 2 * buflen, PAGE_SIZE, &pa);
	if (ch->ch_ring == NULL) {
		printk("vmbus: failed to allocate channel ring\n");
		return (-ENOMEM);
	}
	ch->ch_ring_size = 2 * buflen;

	memset(&ch->ch_wrd, 0, sizeof(ch->ch_wrd));
	ch->ch_wrd.rd_ring = (struct vmbus_bufring *)ch->ch_ring;
	ch->ch_wrd.rd_ring->br_features = VMBUS_BUFRING_PENDING_SND_SZ;
	ch->ch_wrd.rd_size = buflen;
	ch->ch_wrd.rd_dsize = buflen - sizeof(struct vmbus_bufring);
	spinlock_init(&ch->ch_wrd.rd_lock, "vmbus_tx");

	memset(&ch->ch_rrd, 0, sizeof(ch->ch_rrd));
	ch->ch_rrd.rd_ring = (struct vmbus_bufring *)((uint8_t *)ch->ch_ring +
	    buflen);
	ch->ch_rrd.rd_size = buflen;
	ch->ch_rrd.rd_dsize = buflen - sizeof(struct vmbus_bufring);
	spinlock_init(&ch->ch_rrd.rd_lock, "vmbus_rx");

	rv = hv_handle_alloc(ch, ch->ch_ring, 2 * buflen, &ch->ch_ring_gpadl);
	if (rv != 0) {
		printk("vmbus: failed to obtain a PA handle for the ring\n");
		if (rv != -ETIME)	/* the host may have it all the same */
			free_dma_memory(ch->ch_ring, ch->ch_ring_size);
		ch->ch_ring = NULL;
	}
	return (rv);
}

static void
hv_channel_ring_destroy(struct hv_channel *ch)
{
	/* Pages that the host still has stay allocated */
	if (hv_handle_free(ch, ch->ch_ring_gpadl) == 0)
		free_dma_memory(ch->ch_ring, ch->ch_ring_size);
	ch->ch_ring = NULL;
}

static inline void
hv_ring_avail(struct hv_ring_data *rd, uint32_t *towrite, uint32_t *toread)
{
	uint32_t ridx = rd->rd_ring->br_rindex;
	uint32_t widx = rd->rd_ring->br_windex;
	uint32_t r, w;

	if (widx >= ridx)
		w = rd->rd_dsize - (widx - ridx);
	else
		w = ridx - widx;
	r = rd->rd_dsize - w;
	if (towrite)
		*towrite = w;
	if (toread)
		*toread = r;
}

/* The deferred work of a channel */
static void
hv_channel_intr(void *arg)
{
	struct hv_channel *ch = arg;
	struct vmbus_bufring *ring = ch->ch_rrd.rd_ring;
	uint32_t avail;

	ch->ch_handler(ch->ch_ctx);

	/* What came before this makes no interrupt */
	ring->br_imask = 0;
	hv_membar_sync();
	hv_ring_avail(&ch->ch_rrd, NULL, &avail);
	if (avail == 0)
		return;
	ring->br_imask = 1;
	schedule_deferred_work(ch->ch_work);
}

static void
hv_channel_setstate(struct hv_channel *ch, int state)
{
	uint32_t flags = spinlock_disable(&hv_lock);

	ch->ch_state = state;
	spinunlock_enable(&hv_lock, flags);
}

int
hv_channel_open(struct hv_channel *ch, uint32_t buflen, void *udata,
    uint32_t udatalen, void (*handler)(void *), void *arg)
{
	struct hv_softc *sc = &hv_sc;
	struct vmbus_chanmsg_chopen cmd;
	struct vmbus_chanmsg_chopen_resp rsp;
	int rv;

	if (udatalen > sizeof(cmd.chm_udata))
		return (-EINVAL);
	if (ch->ch_ring != NULL)
		return (-EBUSY);

	ch->ch_handler = handler;
	ch->ch_ctx = arg;
	ch->ch_work = create_deferred_work(hv_channel_intr, ch);
	if (ch->ch_work == NULL)
		return (-ENOMEM);
	rv = hv_channel_ring_create(ch, buflen);
	if (rv != 0) {
		delete_deferred_work(ch->ch_work);
		return (rv);
	}

	memset(&cmd, 0, sizeof(cmd));
	cmd.chm_hdr.chm_type = VMBUS_CHANMSG_CHOPEN;
	cmd.chm_openid = ch->ch_id;
	cmd.chm_chanid = ch->ch_id;
	cmd.chm_gpadl = ch->ch_ring_gpadl;
	cmd.chm_txbr_pgcnt = atop(ch->ch_wrd.rd_size);
	cmd.chm_vcpuid = sc->sc_vcpu;
	if (udatalen > 0)
		memcpy(cmd.chm_udata, udata, udatalen);

	/* The host may write to it before it answers */
	hv_channel_setstate(ch, HV_CHANSTATE_OPENED);

	rv = hv_cmd(sc, &cmd, sizeof(cmd), VMBUS_CHANMSG_CHOPEN_RESP, &rsp,
	    sizeof(rsp));
	if (rv == 0 && rsp.chm_status != 0)
		rv = -EIO;
	if (rv != 0) {
		printk("vmbus: opening channel %u failed\n", ch->ch_id);
		hv_channel_setstate(ch, HV_CHANSTATE_CLOSING);
		delete_deferred_work(ch->ch_work);
		hv_channel_ring_destroy(ch);
		hv_channel_setstate(ch, HV_CHANSTATE_OFFERED);
	}
	return (rv);
}

static int
hv_channel_close(struct hv_channel *ch)
{
	struct vmbus_chanmsg_chclose cmd;
	int rv;

	memset(&cmd, 0, sizeof(cmd));
	cmd.chm_hdr.chm_type = VMBUS_CHANMSG_CHCLOSE;
	cmd.chm_chanid = ch->ch_id;

	hv_channel_setstate(ch, HV_CHANSTATE_CLOSING);
	delete_deferred_work(ch->ch_work);
	rv = hv_cmd(&hv_sc, &cmd, sizeof(cmd), 0, NULL, 0);
	if (rv != 0)
		return (rv);	/* and the host keeps the ring */
	hv_channel_ring_destroy(ch);
	hv_channel_setstate(ch, HV_CHANSTATE_OFFERED);
	return (0);
}

static inline void
hv_channel_setevent(struct hv_softc *sc, struct hv_channel *ch)
{
	struct vmbus_mon_trig *mtg;

	/* Each uint32_t represents 32 channels */
	set_bit(ch->ch_id, sc->sc_wevents);
	if (ch->ch_flags & CHF_MONITOR) {
		mtg = &sc->sc_monitor[1]->mnf_trigs[ch->ch_mgroup];
		set_bit(ch->ch_mindex, &mtg->mt_pending);
	} else
		hv_hypercall(HYPERCALL_SIGNAL_EVENT | HYPERCALL_FAST,
		    ch->ch_connid);
}

static inline void
hv_ring_put(struct hv_ring_data *wrd, const uint8_t *data, uint32_t datalen)
{
	uint32_t left = min(datalen, wrd->rd_dsize - wrd->rd_prod);

	memcpy(&wrd->rd_ring->br_data[wrd->rd_prod], data, left);
	memcpy(&wrd->rd_ring->br_data[0], data + left, datalen - left);
	wrd->rd_prod += datalen;
	if (wrd->rd_prod >= wrd->rd_dsize)
		wrd->rd_prod -= wrd->rd_dsize;
}

static inline void
hv_ring_get(struct hv_ring_data *rrd, uint8_t *data, uint32_t datalen,
    int peek)
{
	uint32_t left = min(datalen, rrd->rd_dsize - rrd->rd_cons);

	memcpy(data, &rrd->rd_ring->br_data[rrd->rd_cons], left);
	memcpy(data + left, &rrd->rd_ring->br_data[0], datalen - left);
	if (!peek) {
		rrd->rd_cons += datalen;
		if (rrd->rd_cons >= rrd->rd_dsize)
			rrd->rd_cons -= rrd->rd_dsize;
	}
}

static int
hv_ring_write(struct hv_ring_data *wrd, struct iovec *iov, int iov_cnt,
    int *needsig)
{
	uint64_t indices = 0;
	uint32_t avail, oprod, datalen = sizeof(indices);
	int i;

	for (i = 0; i < iov_cnt; i++)
		datalen += iov[i].iov_len;

	kassertw(datalen <= wrd->rd_dsize);

	hv_ring_avail(wrd, &avail, NULL);
	if (avail <= datalen)
		return (-EAGAIN);

	oprod = wrd->rd_prod;

	for (i = 0; i < iov_cnt; i++)
		hv_ring_put(wrd, iov[i].iov_base, iov[i].iov_len);

	indices = (uint64_t)oprod << 32;
	hv_ring_put(wrd, (uint8_t *)&indices, sizeof(indices));

	hv_membar_sync();
	wrd->rd_ring->br_windex = wrd->rd_prod;
	hv_membar_sync();

	/* Signal when the ring transitions from being empty to non-empty */
	*needsig = wrd->rd_ring->br_imask == 0 &&
	    wrd->rd_ring->br_rindex == oprod;

	return (0);
}

/* Sends a packet: its header, what belongs to that, the data, to 8 bytes */
static int
hv_channel_write(struct hv_channel *ch, struct vmbus_chanpkt_hdr *cph,
    uint32_t cphlen, void *sgl, uint32_t sgllen, void *data, uint32_t datalen,
    uint64_t rid)
{
	struct iovec iov[4];
	uint32_t pktlen, pktlen_aligned, flags;
	uint64_t zeropad = 0;
	int rv, needsig = 0;

	pktlen = cphlen + sgllen + datalen;
	pktlen_aligned = roundup2(pktlen, sizeof(uint64_t));

	VMBUS_CHANPKT_SETLEN(cph->cph_hlen, cphlen + sgllen);
	VMBUS_CHANPKT_SETLEN(cph->cph_tlen, pktlen_aligned);
	cph->cph_tid = rid;

	iov[0].iov_base = cph;
	iov[0].iov_len = cphlen;

	iov[1].iov_base = sgl;
	iov[1].iov_len = sgllen;

	iov[2].iov_base = data;
	iov[2].iov_len = datalen;

	iov[3].iov_base = &zeropad;
	iov[3].iov_len = pktlen_aligned - pktlen;

	flags = spinlock_disable(&ch->ch_wrd.rd_lock);
	rv = hv_ring_write(&ch->ch_wrd, iov, 4, &needsig);
	spinunlock_enable(&ch->ch_wrd.rd_lock, flags);
	if (rv == 0 && needsig)
		hv_channel_setevent(&hv_sc, ch);

	return (rv);
}

int
hv_channel_send(struct hv_channel *ch, void *data, uint32_t datalen,
    uint64_t rid, int type, uint32_t flags)
{
	struct vmbus_chanpkt cp;

	cp.cp_hdr.cph_type = type;
	cp.cp_hdr.cph_flags = flags;
	return (hv_channel_write(ch, &cp.cp_hdr, sizeof(cp), NULL, 0, data,
	    datalen, rid));
}

static int
hv_channel_send_sgl(struct hv_channel *ch, struct vmbus_gpa *sgl,
    uint32_t nsge, void *data, uint32_t datalen, uint64_t rid)
{
	struct vmbus_chanpkt_sglist cp;

	cp.cp_hdr.cph_type = VMBUS_CHANPKT_TYPE_GPA;
	cp.cp_hdr.cph_flags = VMBUS_CHANPKT_FLAG_RC;
	cp.cp_gpa_cnt = nsge;
	cp.cp_rsvd = 0;
	return (hv_channel_write(ch, &cp.cp_hdr, sizeof(cp), sgl,
	    sizeof(struct vmbus_gpa) * nsge, data, datalen, rid));
}

static int
hv_channel_send_prpl(struct hv_channel *ch, struct vmbus_gpa_range *prpl,
    uint32_t npages, void *data, uint32_t datalen, uint64_t rid)
{
	struct vmbus_chanpkt_prplist cp;

	cp.cp_hdr.cph_type = VMBUS_CHANPKT_TYPE_GPA;
	cp.cp_hdr.cph_flags = VMBUS_CHANPKT_FLAG_RC;
	cp.cp_range_cnt = 1;
	cp.cp_rsvd = 0;
	return (hv_channel_write(ch, &cp.cp_hdr, sizeof(cp), prpl,
	    sizeof(*prpl) + npages * sizeof(uint64_t), data, datalen, rid));
}

static int
hv_ring_peek(struct hv_ring_data *rrd, void *data, uint32_t datalen)
{
	uint32_t avail;

	kassertw(datalen <= rrd->rd_dsize);

	hv_ring_avail(rrd, NULL, &avail);
	if (avail < datalen)
		return (-EAGAIN);

	hv_ring_get(rrd, (uint8_t *)data, datalen, 1);
	return (0);
}

static int
hv_ring_read(struct hv_ring_data *rrd, void *data, uint32_t datalen,
    uint32_t offset, int *needsig)
{
	uint32_t total = offset + datalen + sizeof(uint64_t);
	uint32_t avail, pending;
	uint64_t indices;

	kassertw(datalen <= rrd->rd_dsize);

	hv_ring_avail(rrd, NULL, &avail);
	if (avail < total)
		return (-EAGAIN);

	if (offset) {
		rrd->rd_cons += offset;
		if (rrd->rd_cons >= rrd->rd_dsize)
			rrd->rd_cons -= rrd->rd_dsize;
	}

	hv_ring_get(rrd, (uint8_t *)data, datalen, 0);
	hv_ring_get(rrd, (uint8_t *)&indices, sizeof(indices), 0);

	hv_membar_sync();
	rrd->rd_ring->br_rindex = rrd->rd_cons;
	hv_membar_sync();

	/* Signal when this makes the room that the host waits for */
	pending = rrd->rd_ring->br_pending_snd_sz;
	if (pending != 0) {
		hv_ring_avail(rrd, &avail, NULL);
		*needsig = avail > pending && avail - total <= pending;
	}

	return (0);
}

/*
 * Reads a packet: what follows its header, or all of it if raw. One that is
 * longer than the buffer is lost.
 */
int
hv_channel_recv(struct hv_channel *ch, void *data, uint32_t datalen,
    uint32_t *rlen, uint64_t *rid, int raw)
{
	struct vmbus_chanpkt_hdr cph;
	uint32_t offset, pktlen, flags;
	int rv, needsig = 0;

	*rlen = 0;

	flags = spinlock_disable(&ch->ch_rrd.rd_lock);

	if ((rv = hv_ring_peek(&ch->ch_rrd, &cph, sizeof(cph))) != 0) {
		spinunlock_enable(&ch->ch_rrd.rd_lock, flags);
		return (rv);
	}

	offset = raw ? 0 : VMBUS_CHANPKT_GETLEN(cph.cph_hlen);
	pktlen = VMBUS_CHANPKT_GETLEN(cph.cph_tlen) - offset;
	if (pktlen > datalen) {
		printk("vmbus: packet of %u bytes for a buffer of %u\n",
		    pktlen, datalen);
		rv = hv_ring_read(&ch->ch_rrd, data, 0, offset + pktlen,
		    &needsig);
		if (rv == 0)
			rv = -EMSGSIZE;
	} else {
		rv = hv_ring_read(&ch->ch_rrd, data, pktlen, offset,
		    &needsig);
	}
	if (rv == 0) {
		*rlen = pktlen;
		*rid = cph.cph_tid;
	}

	spinunlock_enable(&ch->ch_rrd.rd_lock, flags);
	if (needsig)
		hv_channel_setevent(&hv_sc, ch);

	return (rv);
}

/* How many PFNs can be referenced by the header */
#define HV_NPFNHDR	((VMBUS_MSG_DSIZE_MAX -	\
	  sizeof(struct vmbus_chanmsg_gpadl_conn)) / sizeof(uint64_t))

/* How many PFNs can be referenced by the body */
#define HV_NPFNBODY	((VMBUS_MSG_DSIZE_MAX -	\
	  sizeof(struct vmbus_chanmsg_gpadl_subconn)) / sizeof(uint64_t))

/*
 * Puts the numbers of the buffer's pages from *page on into a message, n at
 * most, and returns how many.
 */
static int
hv_handle_pages(uint8_t *buffer, int *page, int total, uint8_t *msg, int n)
{
	uint64_t pa;
	int i;

	for (i = 0; i < n && *page < total; i++, (*page)++) {
		if (get_kernel_physical_address(buffer + *page * PAGE_SIZE,
		    &pa) != 0)
			return (-EFAULT);
		pa = atop(pa);
		memcpy(msg + i * sizeof(pa), &pa, sizeof(pa));
	}
	return (i);
}

static int
hv_handle_alloc(struct hv_channel *ch, void *buffer, uint32_t buflen,
    uint32_t *handle)
{
	struct hv_softc *sc = &hv_sc;
	union {
		struct vmbus_chanmsg_gpadl_conn hdr;
		struct vmbus_chanmsg_gpadl_subconn body;
		uint8_t data[VMBUS_MSG_DSIZE_MAX];
	} msg;
	struct vmbus_chanmsg_gpadl_connresp rsp;
	/* Total number of pages to reference */
	int total = atop(buflen);
	int n, rv, page = 0;

	kassertw((buflen & (PAGE_SIZE - 1)) == 0);

	/* The length of the list has 16 bits */
	if (sizeof(struct vmbus_gpa_range) + total * sizeof(uint64_t) > 0xffff)
		return (-EINVAL);

	LOCK(sc->sc_cmdlck);
	if (sc->sc_dead) {
		UNLOCK(sc->sc_cmdlck);
		return (-EIO);
	}

	*handle = ++sc->sc_handle;

	memset(&msg, 0, sizeof(msg));
	msg.hdr.chm_hdr.chm_type = VMBUS_CHANMSG_GPADL_CONN;
	msg.hdr.chm_chanid = ch->ch_id;
	msg.hdr.chm_gpadl = *handle;

	/* Single range for a contiguous buffer */
	msg.hdr.chm_range_cnt = 1;
	msg.hdr.chm_range_len = sizeof(struct vmbus_gpa_range) + total *
	    sizeof(uint64_t);
	msg.hdr.chm_range.gpa_ofs = 0;
	msg.hdr.chm_range.gpa_len = buflen;

	hv_expect(sc, VMBUS_CHANMSG_GPADL_CONNRESP, &rsp, sizeof(rsp));

	/* As many pages as possible in the header, the others in bodies */
	n = hv_handle_pages(buffer, &page, total, msg.data + sizeof(msg.hdr),
	    HV_NPFNHDR);
	rv = n < 0 ? n : hv_post(sc, &msg, sizeof(msg.hdr) + n *
	    sizeof(uint64_t));
	while (rv == 0 && page < total) {
		memset(&msg, 0, sizeof(msg));
		msg.body.chm_hdr.chm_type = VMBUS_CHANMSG_GPADL_SUBCONN;
		msg.body.chm_gpadl = *handle;
		n = hv_handle_pages(buffer, &page, total, msg.data +
		    sizeof(msg.body), HV_NPFNBODY);
		rv = n < 0 ? n : hv_post(sc, &msg, sizeof(msg.body) + n *
		    sizeof(uint64_t));
	}
	if (rv == 0)
		rv = hv_reply(sc);
	else
		hv_expect(sc, 0, NULL, 0);
	UNLOCK(sc->sc_cmdlck);

	if (rv == 0 && rsp.chm_status != 0) {
		printk("vmbus: the host does not take %d pages: %#x\n", total,
		    rsp.chm_status);
		rv = -EIO;
	}
	return (rv);
}

static int
hv_handle_free(struct hv_channel *ch, uint32_t handle)
{
	struct vmbus_chanmsg_gpadl_disconn cmd;
	struct vmbus_chanmsg_gpadl_disconnresp rsp;

	memset(&cmd, 0, sizeof(cmd));
	cmd.chm_hdr.chm_type = VMBUS_CHANMSG_GPADL_DISCONN;
	cmd.chm_chanid = ch->ch_id;
	cmd.chm_gpadl = handle;

	return (hv_cmd(&hv_sc, &cmd, sizeof(cmd),
	    VMBUS_CHANMSG_GPADL_DISCONNRESP, &rsp, sizeof(rsp)));
}

static const VMBus_bus_s hv_bus = {
	.get_channel = hv_get_channel,
	.channel_open = hv_channel_open,
	.channel_close = hv_channel_close,
	.channel_send = hv_channel_send,
	.channel_send_sgl = hv_channel_send_sgl,
	.channel_send_prpl = hv_channel_send_prpl,
	.channel_recv = hv_channel_recv,
	.handle_alloc = hv_handle_alloc,
	.handle_free = hv_handle_free,
};

static void *
hv_get_hooks(int version)
{
	if (version != VMBUS_BUS_VERSION)
		return (NULL);
	return ((void *)&hv_bus);
}

status_t
device_init(int nDeviceID)
{
	struct hv_softc *sc = &hv_sc;
	thread_id self = sys_get_thread_id(NULL);
	uint32_t flags;
	int rv;

	if (!hv_detect())
		return (-ENODEV);

	/* The interrupt controller is the processor's own: stay on it */
	flags = cli();
	set_thread_target_cpu(self, get_processor_id());
	put_cpu_flags(flags);

	rv = hv_start(sc);
	if (rv != 0)
		hv_stop(sc);
	set_thread_target_cpu(self, -1);
	if (rv != 0)
		return (rv);

	rv = hv_channel_scan(sc);
	if (rv != 0)
		printk("vmbus: the host has not offered all: %d\n", rv);
	register_busmanager(nDeviceID, VMBUS_BUS_NAME, hv_get_hooks);

	vmbusic_attach(&hvheartbeat);
	vmbusic_attach(&hvshutdown);
	return (0);
}

status_t
device_uninit(int nDeviceID)
{
	return (-EBUSY);
}
