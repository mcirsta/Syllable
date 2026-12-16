/*-
 * Copyright (c) 2009-2012,2016 Microsoft Corp.
 * Copyright (c) 2010-2012 Citrix Inc.
 * Copyright (c) 2012 NetApp Inc.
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

/*
 * A card is a channel of the VMBus. On it run two protocols: NVS, which sets
 * up the buffer for received packets and carries the messages of the other
 * one, and RNDIS, whose messages are the packets and the card's settings.
 *
 * A packet to send is copied behind its RNDIS header into one of the slots,
 * and the slot is free again when the host says so. Received packets are in
 * sections of the receive buffer, which the host may use again after an
 * acknowledgement.
 */

#include <posix/errno.h>
#include <posix/ioctls.h>
#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/device.h>
#include <kernel/dma_map.h>
#include <kernel/malloc.h>
#include <kernel/net.h>
#include <kernel/semaphore.h>
#include <kernel/spinlock.h>
#include <kernel/stdlib.h>
#include <kernel/string.h>
#include <net/sockios.h>
#include <net/if_ether.h>
#include <macros.h>

#include "hypervreg.h"
#include "hypervvar.h"
#include "rndis.h"
#include "ndis.h"
#include "if_hvnreg.h"

#define HVN_NVS_MSGSIZE			32
#define HVN_NVS_BUFSIZE			PAGE_SIZE

/* How long the host may take to answer a request, and to send a packet */
#define HVN_REPLY_TIMEOUT		10000000	/* us */
#define HVN_TX_TIMEOUT			1000000		/* us */

/* The answer to a request, which is at most this long */
#define HVN_RSPSIZE			128

#define HVN_RNDIS_XFER_SIZE		2048

/* The longest frame: no VLAN tag, no jumbo frames */
#define HVN_FRAMESIZE			(ETH_HLEN + 1500)

/*
 * Rx buffer. The host makes sections of somewhat more than a frame of it,
 * about 600. It takes 16MB, but all of that is memory that is never free.
 */
#define HVN_RX_SIZE			(1024 * 1024)

/* Tx slots. One is within a page. */
#define HVN_TX_DESC			64
#define HVN_TX_SLOTSIZE			2048

/*
 * The ring has room for an acknowledgement (56 bytes) of each section, a
 * message (80 bytes) for each slot and a request at the same time, so it is
 * never full.
 */
#define HVN_RINGSIZE			(64 * 1024)

struct hvn_softc {
	struct hvn_softc		*sc_next;
	char				 sc_name[16];
	const VMBus_bus_s		*sc_bus;
	struct hv_channel		*sc_chan;
	bool				 sc_open;	/* the channel is */

	uint8_t				 sc_enaddr[ETH_ALEN];
	int				 sc_proto;

	void				*sc_nvsbuf;	/* packet from the ring */

	/*
	 * One request at a time, with the page it is in and its answer,
	 * under sc_cmdlck.
	 */
	sem_id				 sc_cmdlck;
	sem_id				 sc_replied;	/* the answer is there */
	void				*sc_req;
	uint64_t			 sc_req_pa;
	uint32_t			 sc_id;		/* of the last request */

	/* Rx buffer */
	uint8_t				*sc_rx_buf;
	uint32_t			 sc_rx_hndl;

	/* Tx slots */
	uint8_t				*sc_tx_buf;
	uint64_t			 sc_tx_pa;
	sem_id				 sc_tx_free;	/* counts sc_tx_slot */

	/* What the channel's handler uses too */
	SpinLock_s			 sc_lock;
	NetQueue_s			*sc_rxq;	/* NULL: stopped */
	uint32_t			 sc_awaited;	/* request, 0: none */
	uint32_t			 sc_rsplen;
	uint8_t				 sc_rsp[HVN_RSPSIZE];
	int				 sc_tx_nfree;
	uint8_t				 sc_tx_slot[HVN_TX_DESC];
	bool				 sc_tx_busy[HVN_TX_DESC];
};

static struct hvn_softc *hvn_cards;

/* The answer to a request came. One that nobody waits for is dropped. */
static void
hvn_reply(struct hvn_softc *sc, uint32_t id, const void *data, uint32_t len)
{
	uint32_t flags;
	bool awaited;

	flags = spinlock_disable(&sc->sc_lock);
	awaited = id != 0 && sc->sc_awaited == id;
	if (awaited) {
		sc->sc_awaited = 0;
		sc->sc_rsplen = min(len, HVN_RSPSIZE);
		memcpy(sc->sc_rsp, data, sc->sc_rsplen);
	}
	spinunlock_enable(&sc->sc_lock, flags);
	if (awaited)
		UNLOCK(sc->sc_replied);
}

static void
hvn_expect(struct hvn_softc *sc, uint32_t id)
{
	uint32_t flags = spinlock_disable(&sc->sc_lock);

	sc->sc_awaited = id;
	spinunlock_enable(&sc->sc_lock, flags);
}

/* Waits for an answer of at least len bytes, which is then in sc_rsp */
static int
hvn_wait(struct hvn_softc *sc, uint32_t len)
{
	uint32_t flags;
	bool late;

	if (lock_semaphore(sc->sc_replied, SEM_NOSIG, HVN_REPLY_TIMEOUT) != 0) {
		flags = spinlock_disable(&sc->sc_lock);
		late = sc->sc_awaited == 0;	/* it came just now */
		sc->sc_awaited = 0;
		spinunlock_enable(&sc->sc_lock, flags);
		if (!late) {
			printk("%s: the host does not answer\n", sc->sc_name);
			return (-ETIME);
		}
		LOCK(sc->sc_replied);
	}
	return (sc->sc_rsplen < len ? -EIO : 0);
}

/*
 * NVS
 */

static int
hvn_nvs_cmd(struct hvn_softc *sc, void *cmd, uint32_t cmdsize,
    uint32_t rsplen)
{
	uint32_t id = 0;
	int rv;

	kassertw(cmdsize >= HVN_NVS_REQSIZE_MIN);

	if (rsplen > 0) {
		id = ++sc->sc_id;
		hvn_expect(sc, id);
	}
	rv = sc->sc_bus->channel_send(sc->sc_chan, cmd, cmdsize, id,
	    VMBUS_CHANPKT_TYPE_INBAND,
	    rsplen > 0 ? VMBUS_CHANPKT_FLAG_RC : 0);
	if (rv != 0)
		hvn_expect(sc, 0);
	else if (rsplen > 0)
		rv = hvn_wait(sc, rsplen);
	return (rv);
}

static int
hvn_nvs_attach(struct hvn_softc *sc)
{
	static const uint32_t protos[] = {
		HVN_NVS_PROTO_VERSION_5, HVN_NVS_PROTO_VERSION_4,
		HVN_NVS_PROTO_VERSION_2, HVN_NVS_PROTO_VERSION_1
	};
	struct hvn_nvs_init cmd;
	struct hvn_nvs_init_resp *rsp = (void *)sc->sc_rsp;
	struct hvn_nvs_ndis_init ncmd;
	struct hvn_nvs_ndis_conf ccmd;
	uint32_t ndisver;
	int i, rv;

	memset(&cmd, 0, sizeof(cmd));
	cmd.nvs_type = HVN_NVS_TYPE_INIT;
	for (i = 0; i < sizeof(protos) / sizeof(protos[0]); i++) {
		cmd.nvs_ver_min = cmd.nvs_ver_max = protos[i];
		rv = hvn_nvs_cmd(sc, &cmd, sizeof(cmd), sizeof(*rsp));
		if (rv != 0)
			return (rv);
		if (rsp->nvs_status == HVN_NVS_STATUS_OK) {
			sc->sc_proto = protos[i];
			break;
		}
	}
	if (sc->sc_proto == 0) {
		printk("%s: no common protocol version\n", sc->sc_name);
		return (-EIO);
	}

	if (sc->sc_proto >= HVN_NVS_PROTO_VERSION_2) {
		memset(&ccmd, 0, sizeof(ccmd));
		ccmd.nvs_type = HVN_NVS_TYPE_NDIS_CONF;
		ccmd.nvs_mtu = HVN_FRAMESIZE;
		rv = hvn_nvs_cmd(sc, &ccmd, sizeof(ccmd), 0);
		if (rv != 0)
			return (rv);
	}

	memset(&ncmd, 0, sizeof(ncmd));
	ncmd.nvs_type = HVN_NVS_TYPE_NDIS_INIT;
	if (sc->sc_proto <= HVN_NVS_PROTO_VERSION_4)
		ndisver = NDIS_VERSION_6_1;
	else
		ndisver = NDIS_VERSION_6_30;
	ncmd.nvs_ndis_major = (ndisver & 0xffff0000) >> 16;
	ncmd.nvs_ndis_minor = (ndisver & 0x0000ffff);
	return (hvn_nvs_cmd(sc, &ncmd, sizeof(ncmd), 0));
}

static int
hvn_rx_ring_create(struct hvn_softc *sc)
{
	struct hvn_nvs_rxbuf_conn cmd;
	struct hvn_nvs_rxbuf_conn_resp *rsp = (void *)sc->sc_rsp;
	uint64_t pa;
	int rv;

	sc->sc_rx_buf = alloc_dma_memory(NULL, HVN_RX_SIZE, PAGE_SIZE, &pa);
	if (sc->sc_rx_buf == NULL)
		return (-ENOMEM);
	rv = sc->sc_bus->handle_alloc(sc->sc_chan, sc->sc_rx_buf, HVN_RX_SIZE,
	    &sc->sc_rx_hndl);
	if (rv != 0) {
		if (rv != -ETIME)	/* the host may have it all the same */
			free_dma_memory(sc->sc_rx_buf, HVN_RX_SIZE);
		sc->sc_rx_buf = NULL;
		return (rv);
	}

	memset(&cmd, 0, sizeof(cmd));
	cmd.nvs_type = HVN_NVS_TYPE_RXBUF_CONN;
	cmd.nvs_gpadl = sc->sc_rx_hndl;
	cmd.nvs_sig = HVN_NVS_RXBUF_SIG;
	rv = hvn_nvs_cmd(sc, &cmd, sizeof(cmd), sizeof(*rsp));
	if (rv != 0)
		return (rv);
	if (rsp->nvs_status != HVN_NVS_STATUS_OK || rsp->nvs_nsect != 1) {
		printk("%s: the host does not take the receive buffer: "
		    "status %u, %u sections\n", sc->sc_name, rsp->nvs_status,
		    rsp->nvs_nsect);
		return (-EIO);
	}
	return (0);
}

/* After the channel is closed */
static void
hvn_rx_ring_destroy(struct hvn_softc *sc)
{
	if (sc->sc_rx_buf == NULL)
		return;
	/* Pages that the host still has stay allocated */
	if (sc->sc_bus->handle_free(sc->sc_chan, sc->sc_rx_hndl) == 0)
		free_dma_memory(sc->sc_rx_buf, HVN_RX_SIZE);
	sc->sc_rx_buf = NULL;
}

/*
 * Sending
 */

static int
hvn_tx_ring_create(struct hvn_softc *sc)
{
	int i;

	sc->sc_tx_buf = alloc_dma_memory(NULL, HVN_TX_DESC * HVN_TX_SLOTSIZE,
	    PAGE_SIZE, &sc->sc_tx_pa);
	if (sc->sc_tx_buf == NULL)
		return (-ENOMEM);
	for (i = 0; i < HVN_TX_DESC; i++)
		sc->sc_tx_slot[i] = i;
	sc->sc_tx_nfree = HVN_TX_DESC;
	return (0);
}

static void
hvn_tx_put(struct hvn_softc *sc, uint32_t slot)
{
	uint32_t flags;
	bool busy;

	flags = spinlock_disable(&sc->sc_lock);
	busy = sc->sc_tx_busy[slot];
	if (busy) {
		sc->sc_tx_busy[slot] = false;
		sc->sc_tx_slot[sc->sc_tx_nfree++] = slot;
	}
	spinunlock_enable(&sc->sc_lock, flags);
	if (busy)
		UNLOCK(sc->sc_tx_free);
	else
		printk("%s: slot %u was not sent\n", sc->sc_name, slot);
}

/* The host is done with a message: a slot's, or a request's */
static void
hvn_txeof(struct hvn_softc *sc, uint64_t tid)
{
	uint32_t id = tid >> 32;

	if ((tid & 0xffffffffU) != 0)
		return;
	id -= HVN_NVS_CHIM_SIG;
	if (id >= HVN_TX_DESC) {
		printk("%s: no slot %u\n", sc->sc_name, id);
		return;
	}
	hvn_tx_put(sc, id);
}

/* Sends an RNDIS message, which is within a page */
static int
hvn_rndis_output(struct hvn_softc *sc, uint64_t pa, uint32_t mtype,
    uint32_t len, uint64_t tid)
{
	struct hvn_nvs_rndis msg;
	struct vmbus_gpa sgl;

	memset(&msg, 0, sizeof(msg));
	msg.nvs_type = HVN_NVS_TYPE_RNDIS;
	msg.nvs_rndis_mtype = mtype;
	msg.nvs_chim_idx = HVN_NVS_CHIM_IDX_INVALID;

	sgl.gpa_page = pa / PAGE_SIZE;
	sgl.gpa_ofs = pa % PAGE_SIZE;
	sgl.gpa_len = len;
	return (sc->sc_bus->channel_send_sgl(sc->sc_chan, &sgl, 1, &msg,
	    sizeof(msg), tid));
}

static int
hvn_write(void *node, void *cookie, off_t pos, const void *buf, size_t len)
{
	struct hvn_softc *sc = node;
	struct rndis_packet_msg *pkt;
	uint32_t slot, flags;
	int rv;

	if (len > HVN_FRAMESIZE)
		return (-EMSGSIZE);

	rv = lock_semaphore(sc->sc_tx_free, SEM_NOSIG, HVN_TX_TIMEOUT);
	if (rv != 0)
		return (rv);
	flags = spinlock_disable(&sc->sc_lock);
	slot = sc->sc_tx_slot[--sc->sc_tx_nfree];
	sc->sc_tx_busy[slot] = true;
	spinunlock_enable(&sc->sc_lock, flags);

	pkt = (void *)(sc->sc_tx_buf + slot * HVN_TX_SLOTSIZE);
	memset(pkt, 0, sizeof(*pkt));
	pkt->rm_type = REMOTE_NDIS_PACKET_MSG;
	pkt->rm_len = sizeof(*pkt) + len;
	pkt->rm_dataoffset = RNDIS_DATA_OFFSET;
	pkt->rm_datalen = len;
	memcpy(pkt + 1, buf, len);

	rv = hvn_rndis_output(sc, sc->sc_tx_pa + slot * HVN_TX_SLOTSIZE,
	    HVN_NVS_RNDIS_MTYPE_DATA, pkt->rm_len,
	    (uint64_t)(slot + HVN_NVS_CHIM_SIG) << 32);
	if (rv != 0) {
		printk("%s: sending failed: %d\n", sc->sc_name, rv);
		hvn_tx_put(sc, slot);
		return (rv);
	}
	return (len);
}

/*
 * Receiving
 */

static void
hvn_rxeof(struct hvn_softc *sc, const uint8_t *buf, uint32_t len)
{
	struct rndis_packet_msg pkt;
	PacketBuf_s *skb;
	uint32_t flags;

	if (len < sizeof(pkt)) {
		printk("%s: data packet too short: %u\n", sc->sc_name, len);
		return;
	}
	memcpy(&pkt, buf, sizeof(pkt));
	len -= RNDIS_HEADER_OFFSET;
	if (pkt.rm_dataoffset > len || pkt.rm_datalen > len -
	    pkt.rm_dataoffset || pkt.rm_datalen > HVN_FRAMESIZE) {
		printk("%s: data packet out of bounds: %u@%u\n", sc->sc_name,
		    pkt.rm_datalen, pkt.rm_dataoffset);
		return;
	}

	skb = alloc_pkt_buffer(pkt.rm_datalen);
	if (skb == NULL)
		return;
	memcpy(skb->pb_pData, buf + RNDIS_HEADER_OFFSET + pkt.rm_dataoffset,
	    pkt.rm_datalen);
	skb->pb_uMacHdr.pRaw = skb->pb_pData;

	/* The queue may go away as soon as it is not in sc_rxq any more */
	flags = spinlock_disable(&sc->sc_lock);
	if (sc->sc_rxq != NULL) {
		enqueue_packet(sc->sc_rxq, skb);
		skb = NULL;
	}
	spinunlock_enable(&sc->sc_lock, flags);
	if (skb != NULL)
		free_pkt_buffer(skb);
}

static void
hvn_rndis_status(struct hvn_softc *sc, const uint8_t *buf, uint32_t len)
{
	struct rndis_status_msg msg;

	/* The host tells the state at the start too */
	if (len < sizeof(msg) || sc->sc_rxq == NULL)
		return;
	memcpy(&msg, buf, sizeof(msg));
	if (msg.rm_status == RNDIS_STATUS_MEDIA_CONNECT)
		printk("%s: connected\n", sc->sc_name);
	else if (msg.rm_status == RNDIS_STATUS_MEDIA_DISCONNECT)
		printk("%s: not connected\n", sc->sc_name);
}

/* One RNDIS message from the receive buffer */
static void
hvn_rndis_input(struct hvn_softc *sc, const uint8_t *buf, uint32_t len)
{
	struct rndis_comp_hdr hdr;

	if (len < sizeof(hdr)) {
		printk("%s: message of %u bytes\n", sc->sc_name, len);
		return;
	}
	memcpy(&hdr, buf, sizeof(hdr));
	switch (hdr.rm_type) {
	case REMOTE_NDIS_PACKET_MSG:
		hvn_rxeof(sc, buf, len);
		break;
	case REMOTE_NDIS_INITIALIZE_CMPLT:
	case REMOTE_NDIS_QUERY_CMPLT:
	case REMOTE_NDIS_SET_CMPLT:
		hvn_reply(sc, hdr.rm_rid, buf, len);
		break;
	case REMOTE_NDIS_INDICATE_STATUS_MSG:
		hvn_rndis_status(sc, buf, len);
		break;
	default:
		printk("%s: unhandled RNDIS message type %#x\n", sc->sc_name,
		    hdr.rm_type);
	}
}

static void
hvn_rxbuf_input(struct hvn_softc *sc, struct vmbus_chanpkt_prplist *cp,
    uint32_t rlen)
{
	struct hvn_nvs_rndis_ack cmd;
	uint32_t i, off, len;
	int rv;

	if (rlen < sizeof(*cp) || cp->cp_range_cnt > (rlen - sizeof(*cp)) /
	    sizeof(cp->cp_range[0])) {
		printk("%s: packet of %u bytes is too short\n", sc->sc_name,
		    rlen);
		return;
	}
	for (i = 0; i < cp->cp_range_cnt; i++) {
		off = cp->cp_range[i].gpa_ofs;
		len = cp->cp_range[i].gpa_len;
		if (off > HVN_RX_SIZE || len > HVN_RX_SIZE - off) {
			printk("%s: not in the receive buffer: %u@%u\n",
			    sc->sc_name, len, off);
			continue;
		}
		hvn_rndis_input(sc, sc->sc_rx_buf + off, len);
	}

	memset(&cmd, 0, sizeof(cmd));
	cmd.nvs_type = HVN_NVS_TYPE_RNDIS_ACK;
	cmd.nvs_status = HVN_NVS_STATUS_OK;
	rv = sc->sc_bus->channel_send(sc->sc_chan, &cmd, sizeof(cmd),
	    cp->cp_hdr.cph_tid, VMBUS_CHANPKT_TYPE_COMP, 0);
	if (rv != 0)
		printk("%s: acknowledgement failed: %d\n", sc->sc_name, rv);
}

/* The channel's handler */
static void
hvn_nvs_intr(void *arg)
{
	struct hvn_softc *sc = arg;
	struct vmbus_chanpkt_hdr *cph = sc->sc_nvsbuf;
	const struct hvn_nvs_hdr *nvs;
	uint64_t rid;
	uint32_t rlen, hlen;
	int rv;

	while ((rv = sc->sc_bus->channel_recv(sc->sc_chan, sc->sc_nvsbuf,
	    HVN_NVS_BUFSIZE, &rlen, &rid, 1)) != -EAGAIN) {
		if (rv != 0)
			continue;
		hlen = VMBUS_CHANPKT_GETLEN(cph->cph_hlen);
		if (rlen < sizeof(*nvs) || hlen > rlen - sizeof(*nvs))
			continue;
		nvs = VMBUS_CHANPKT_CONST_DATA(cph);

		if (cph->cph_type == VMBUS_CHANPKT_TYPE_COMP) {
			if (nvs->nvs_type == HVN_NVS_TYPE_RNDIS_ACK)
				hvn_txeof(sc, rid);
			else
				hvn_reply(sc, rid, nvs, rlen - hlen);
		} else if (cph->cph_type == VMBUS_CHANPKT_TYPE_RXBUF &&
		    nvs->nvs_type == HVN_NVS_TYPE_RNDIS)
			hvn_rxbuf_input(sc, sc->sc_nvsbuf, rlen);
		/* Others are notes about functions that we do not use */
	}
}

/*
 * RNDIS requests
 */

/* Sends the request in sc_req, all but its number being there */
static int
hvn_rndis_cmd(struct hvn_softc *sc, uint32_t rsplen)
{
	struct rndis_comp_hdr *hdr = sc->sc_req;
	int rv;

	hdr->rm_rid = ++sc->sc_id;
	if (rsplen > 0)
		hvn_expect(sc, hdr->rm_rid);
	rv = hvn_rndis_output(sc, sc->sc_req_pa, HVN_NVS_RNDIS_MTYPE_CTRL,
	    hdr->rm_len, hdr->rm_rid);
	if (rv != 0)
		hvn_expect(sc, 0);
	else if (rsplen > 0)
		rv = hvn_wait(sc, rsplen);
	if (rv == 0 && rsplen > 0 && ((struct rndis_comp_hdr *)
	    sc->sc_rsp)->rm_status != RNDIS_STATUS_SUCCESS)
		rv = -EIO;
	return (rv);
}

static int
hvn_rndis_attach(struct hvn_softc *sc)
{
	struct rndis_init_req *req = sc->sc_req;

	memset(req, 0, sizeof(*req));
	req->rm_type = REMOTE_NDIS_INITIALIZE_MSG;
	req->rm_len = sizeof(*req);
	req->rm_ver_major = RNDIS_VERSION_MAJOR;
	req->rm_ver_minor = RNDIS_VERSION_MINOR;
	req->rm_max_xfersz = HVN_RNDIS_XFER_SIZE;
	return (hvn_rndis_cmd(sc, sizeof(struct rndis_init_comp)));
}

static void
hvn_rndis_detach(struct hvn_softc *sc)
{
	struct rndis_halt_req *req = sc->sc_req;

	memset(req, 0, sizeof(*req));
	req->rm_type = REMOTE_NDIS_HALT_MSG;
	req->rm_len = sizeof(*req);
	hvn_rndis_cmd(sc, 0);
}

static int
hvn_rndis_query(struct hvn_softc *sc, uint32_t oid, void *res, uint32_t len)
{
	struct rndis_query_req *req = sc->sc_req;
	struct rndis_query_comp *cmp = (void *)sc->sc_rsp;
	uint32_t room;
	int rv;

	LOCK(sc->sc_cmdlck);
	memset(req, 0, sizeof(*req));
	req->rm_type = REMOTE_NDIS_QUERY_MSG;
	req->rm_len = sizeof(*req);
	req->rm_oid = oid;
	req->rm_infobufoffset = sizeof(*req) - RNDIS_HEADER_OFFSET;
	rv = hvn_rndis_cmd(sc, sizeof(*cmp));
	if (rv == 0) {
		room = sc->sc_rsplen - RNDIS_HEADER_OFFSET;
		if (cmp->rm_infobuflen != len || len > room ||
		    cmp->rm_infobufoffset > room - len)
			rv = -EIO;
		else
			memcpy(res, sc->sc_rsp + RNDIS_HEADER_OFFSET +
			    cmp->rm_infobufoffset, len);
	}
	UNLOCK(sc->sc_cmdlck);
	return (rv);
}

static int
hvn_rndis_set(struct hvn_softc *sc, uint32_t oid, const void *data,
    uint32_t length)
{
	struct rndis_set_req *req = sc->sc_req;
	int rv;

	kassertw(sizeof(*req) + length <= PAGE_SIZE);

	LOCK(sc->sc_cmdlck);
	memset(req, 0, sizeof(*req));
	req->rm_type = REMOTE_NDIS_SET_MSG;
	req->rm_len = sizeof(*req) + length;
	req->rm_oid = oid;
	req->rm_infobuflen = length;
	req->rm_infobufoffset = sizeof(*req) - RNDIS_HEADER_OFFSET;
	memcpy(req + 1, data, length);
	rv = hvn_rndis_cmd(sc, sizeof(struct rndis_set_comp));
	UNLOCK(sc->sc_cmdlck);
	return (rv);
}

/*
 * Our network code makes and checks the checksums itself, and takes no
 * packets that were joined.
 */
static int
hvn_set_capabilities(struct hvn_softc *sc)
{
	struct ndis_offload_params params;
	uint32_t len;

	memset(&params, 0, sizeof(params));
	params.ndis_hdr.ndis_type = NDIS_OBJTYPE_DEFAULT;
	if (sc->sc_proto <= HVN_NVS_PROTO_VERSION_4) {
		params.ndis_hdr.ndis_rev = NDIS_OFFLOAD_PARAMS_REV_2;
		len = NDIS_OFFLOAD_PARAMS_SIZE_6_1;
	} else {
		params.ndis_hdr.ndis_rev = NDIS_OFFLOAD_PARAMS_REV_3;
		len = NDIS_OFFLOAD_PARAMS_SIZE;
		params.ndis_rsc_ip4 = NDIS_OFFLOAD_RSC_OFF;
		params.ndis_rsc_ip6 = NDIS_OFFLOAD_RSC_OFF;
	}
	params.ndis_hdr.ndis_size = len;
	params.ndis_ip4csum = NDIS_OFFLOAD_PARAM_OFF;
	params.ndis_tcp4csum = NDIS_OFFLOAD_PARAM_OFF;
	params.ndis_udp4csum = NDIS_OFFLOAD_PARAM_OFF;
	params.ndis_tcp6csum = NDIS_OFFLOAD_PARAM_OFF;
	params.ndis_udp6csum = NDIS_OFFLOAD_PARAM_OFF;
	params.ndis_lsov2_ip4 = NDIS_OFFLOAD_LSOV2_OFF;
	params.ndis_lsov2_ip6 = NDIS_OFFLOAD_LSOV2_OFF;
	return (hvn_rndis_set(sc, OID_TCP_OFFLOAD_PARAMETERS, &params, len));
}

/* Which packets the host passes on: none at first */
static int
hvn_set_filter(struct hvn_softc *sc, uint32_t filter)
{
	return (hvn_rndis_set(sc, OID_GEN_CURRENT_PACKET_FILTER, &filter,
	    sizeof(filter)));
}

static void
hvn_set_queue(struct hvn_softc *sc, NetQueue_s *rxq)
{
	uint32_t flags = spinlock_disable(&sc->sc_lock);

	sc->sc_rxq = rxq;
	spinunlock_enable(&sc->sc_lock, flags);
}

/*
 * The device
 */

static status_t
hvn_ioctl(void *node, void *cookie, uint32 command, void *args,
    bool from_kernel)
{
	struct hvn_softc *sc = node;
	int rv;

	switch (command) {
	case SIOC_ETH_START:
		hvn_set_queue(sc, args);
		rv = hvn_set_filter(sc, NDIS_PACKET_TYPE_BROADCAST |
		    NDIS_PACKET_TYPE_DIRECTED);
		if (rv != 0)
			hvn_set_queue(sc, NULL);
		return (rv);
	case SIOC_ETH_STOP:
		hvn_set_queue(sc, NULL);
		return (hvn_set_filter(sc, 0));
	case SIOCGIFHWADDR:
		memcpy(((struct ifreq *)args)->ifr_hwaddr.sa_data,
		    sc->sc_enaddr, ETH_ALEN);
		return (0);
	default:
		return (-ENOSYS);
	}
}

static status_t
hvn_open(void *node, uint32 flags, void **cookie)
{
	return (0);
}

static status_t
hvn_close(void *node, void *cookie)
{
	return (0);
}

static DeviceOperations_s hvn_ops = {
	.open = hvn_open,
	.close = hvn_close,
	.ioctl = hvn_ioctl,
	.write = hvn_write,
};

static void
hvn_detach(struct hvn_softc *sc)
{
	if (sc->sc_open && sc->sc_bus->channel_close(sc->sc_chan) != 0)
		return;		/* the host still uses all of it */
	hvn_rx_ring_destroy(sc);
	if (sc->sc_tx_buf != NULL)
		free_dma_memory(sc->sc_tx_buf, HVN_TX_DESC * HVN_TX_SLOTSIZE);
	if (sc->sc_req != NULL)
		free_dma_memory(sc->sc_req, PAGE_SIZE);
	if (sc->sc_nvsbuf != NULL)
		kfree(sc->sc_nvsbuf);
	if (sc->sc_cmdlck >= 0)
		delete_semaphore(sc->sc_cmdlck);
	if (sc->sc_replied >= 0)
		delete_semaphore(sc->sc_replied);
	if (sc->sc_tx_free >= 0)
		delete_semaphore(sc->sc_tx_free);
	kfree(sc);
}

static int
hvn_attach(int devid, const VMBus_bus_s *bus, struct hv_channel *chan, int n)
{
	struct hvn_softc *sc;
	char path[32];
	int handle, rv;

	sc = kmalloc(sizeof(*sc), MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAIL);
	if (sc == NULL)
		return (-ENOMEM);
	sprintf(sc->sc_name, "hvn-%d", n);
	sc->sc_bus = bus;
	sc->sc_chan = chan;
	spinlock_init(&sc->sc_lock, "hvn");
	sc->sc_cmdlck = CREATE_MUTEX("hvn_cmd");
	sc->sc_replied = create_semaphore("hvn_replied", 0, 0);
	sc->sc_tx_free = create_semaphore("hvn_tx_free", HVN_TX_DESC, 0);
	sc->sc_nvsbuf = kmalloc(HVN_NVS_BUFSIZE, MEMF_KERNEL | MEMF_OKTOFAIL);
	sc->sc_req = alloc_dma_memory(NULL, PAGE_SIZE, PAGE_SIZE,
	    &sc->sc_req_pa);
	rv = hvn_tx_ring_create(sc);
	if (rv != 0 || sc->sc_cmdlck < 0 || sc->sc_replied < 0 ||
	    sc->sc_tx_free < 0 || sc->sc_nvsbuf == NULL ||
	    sc->sc_req == NULL) {
		rv = -ENOMEM;
		goto detach;
	}

	rv = bus->channel_open(chan, HVN_RINGSIZE, NULL, 0, hvn_nvs_intr, sc);
	if (rv != 0)
		goto detach;
	sc->sc_open = true;

	/* Nobody else has the card yet, so these need no sc_cmdlck */
	if ((rv = hvn_nvs_attach(sc)) != 0 ||
	    (rv = hvn_rx_ring_create(sc)) != 0 ||
	    (rv = hvn_rndis_attach(sc)) != 0)
		goto detach;

	if ((rv = hvn_set_capabilities(sc)) != 0 ||
	    (rv = hvn_rndis_query(sc, OID_802_3_PERMANENT_ADDRESS,
	    sc->sc_enaddr, ETH_ALEN)) != 0) {
		hvn_rndis_detach(sc);
		goto detach;
	}

	sprintf(path, "net/eth/%s", sc->sc_name);
	handle = register_device("", VMBUS_BUS_NAME);
	claim_device(devid, handle, "Hyper-V network card", DEVICE_NET);
	rv = create_device_node(devid, handle, path, &hvn_ops, sc);
	if (rv < 0) {
		unregister_device(handle);
		hvn_rndis_detach(sc);
		goto detach;
	}

	printk("%s: channel %u, NVS %d.%d, address "
	    "%02x:%02x:%02x:%02x:%02x:%02x\n", sc->sc_name, chan->ch_id,
	    sc->sc_proto >> 16, sc->sc_proto & 0xffff, sc->sc_enaddr[0],
	    sc->sc_enaddr[1], sc->sc_enaddr[2], sc->sc_enaddr[3],
	    sc->sc_enaddr[4], sc->sc_enaddr[5]);
	sc->sc_next = hvn_cards;
	hvn_cards = sc;
	return (0);

 detach:
	printk("%s: not started: %d\n", sc->sc_name, rv);
	hvn_detach(sc);
	return (rv);
}

status_t
device_init(int nDeviceID)
{
	const VMBus_bus_s *bus;
	struct hv_channel *chan;
	int n;

	bus = get_busmanager(VMBUS_BUS_NAME, VMBUS_BUS_VERSION);
	if (bus == NULL)
		return (-ENODEV);

	for (n = 0; (chan = bus->get_channel("network", n)) != NULL; n++)
		hvn_attach(nDeviceID, bus, chan, n);
	return (hvn_cards != NULL ? 0 : -ENODEV);
}

status_t
device_uninit(int nDeviceID)
{
	struct hvn_softc *sc;

	while ((sc = hvn_cards) != NULL) {
		hvn_cards = sc->sc_next;
		hvn_rndis_detach(sc);
		hvn_detach(sc);
	}
	return (0);
}
