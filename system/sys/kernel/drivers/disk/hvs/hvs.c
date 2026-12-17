/*-
 * Copyright (c) 2009-2012,2016 Microsoft Corp.
 * Copyright (c) 2012 NetApp Inc.
 * Copyright (c) 2012 Citrix Inc.
 * Copyright (c) 2017 Mike Belopuhov <mike@esdenera.com>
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
 * A disk controller is a channel of the VMBus, for which the SCSI bus manager
 * has a host. Hyper-V offers two types: "scsi" for a SCSI controller with all
 * its disks, and "ide" for a single disk of the emulated IDE controller, which
 * the IDE driver must then leave alone (drivers/hcd/ata_pci). Both take SCSI
 * commands. The disks of a SCSI controller are units of one target, and there
 * can be gaps between them, so the SCSI bus manager sees each as a device of
 * its own.
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/device.h>
#include <kernel/dma_map.h>
#include <kernel/malloc.h>
#include <kernel/scsi.h>
#include <kernel/semaphore.h>
#include <kernel/spinlock.h>
#include <kernel/stdlib.h>
#include <kernel/string.h>
#include <macros.h>

#include "hypervreg.h"
#include "hypervvar.h"

#define HVS_PROTO_VERSION_WIN6		 0x200
#define HVS_PROTO_VERSION_WIN7		 0x402
#define HVS_PROTO_VERSION_WIN8		 0x501
#define HVS_PROTO_VERSION_WIN8_1	 0x600
#define HVS_PROTO_VERSION_WIN10		 0x602

#define HVS_MSG_IODONE			 0x01
#define HVS_MSG_DEVGONE			 0x02
#define HVS_MSG_ENUMERATE		 0x0b

#define HVS_REQ_SCSIIO			 0x03
#define HVS_REQ_STARTINIT		 0x07
#define HVS_REQ_FINISHINIT		 0x08
#define HVS_REQ_QUERYPROTO		 0x09
#define HVS_REQ_QUERYPROPS		 0x0a

struct hvs_cmd_hdr {
	uint32_t		 hdr_op;
	uint32_t		 hdr_flags;
	uint32_t		 hdr_status;
#define cmd_op			 cmd_hdr.hdr_op
#define cmd_flags		 cmd_hdr.hdr_flags
#define cmd_status		 cmd_hdr.hdr_status
} __packed;

/* Negotiate version */
struct hvs_cmd_ver {
	struct hvs_cmd_hdr	 cmd_hdr;
	uint16_t		 cmd_ver;
	uint16_t		 cmd_rev;
} __packed;

/* Query channel properties */
struct hvs_chp {
	uint16_t		 chp_proto;
	uint8_t			 chp_path;
	uint8_t			 chp_target;
	uint16_t		 chp_maxchan;
	uint16_t		 chp_port;
	uint32_t		 chp_chflags;
	uint32_t		 chp_maxfer;
	uint64_t		 chp_chanid;
} __packed;

struct hvs_cmd_chp {
	struct hvs_cmd_hdr	 cmd_hdr;
	struct hvs_chp		 cmd_chp;
} __packed;

#define SENSE_DATA_LEN_WIN7		 18
#define SENSE_DATA_LEN			 20
#define MAX_SRB_DATA			 20

/* SCSI Request Block */
struct hvs_srb {
	uint16_t		 srb_reqlen;
	uint8_t			 srb_iostatus;
	uint8_t			 srb_scsistatus;

	uint8_t			 srb_initiator;
	uint8_t			 srb_bus;
	uint8_t			 srb_target;
	uint8_t			 srb_lun;

	uint8_t			 srb_cdblen;
	uint8_t			 srb_senselen;
	uint8_t			 srb_direction;
	uint8_t			 _reserved;

	uint32_t		 srb_datalen;
	uint8_t			 srb_data[MAX_SRB_DATA];
} __packed;

#define SRB_DATA_WRITE			 0
#define SRB_DATA_READ			 1
#define SRB_DATA_NONE			 2

#define SRB_STATUS_PENDING		 0x00
#define SRB_STATUS_SUCCESS		 0x01
#define SRB_STATUS_ABORTED		 0x02
#define SRB_STATUS_ERROR		 0x04
#define SRB_STATUS_DATA_OVERRUN		 0x12
#define SRB_STATUS_INVALID_LUN		 0x20
#define SRB_STATUS_QUEUE_FROZEN		 0x40
#define SRB_STATUS_AUTOSENSE_VALID	 0x80

#define SRB_FLAGS_QUEUE_ACTION_ENABLE	 0x00000002
#define SRB_FLAGS_DISABLE_DISCONNECT	 0x00000004
#define SRB_FLAGS_DISABLE_SYNCH_TRANSFER 0x00000008
#define SRB_FLAGS_BYPASS_FROZEN_QUEUE	 0x00000010
#define SRB_FLAGS_DISABLE_AUTOSENSE	 0x00000020
#define SRB_FLAGS_DATA_IN		 0x00000040
#define SRB_FLAGS_DATA_OUT		 0x00000080
#define SRB_FLAGS_NO_DATA_TRANSFER	 0x00000000
#define SRB_FLAGS_NO_QUEUE_FREEZE	 0x00000100
#define SRB_FLAGS_ADAPTER_CACHE_ENABLE	 0x00000200
#define SRB_FLAGS_FREE_SENSE_BUFFER	 0x00000400

struct hvs_cmd_io {
	struct hvs_cmd_hdr	 cmd_hdr;
	struct hvs_srb		 cmd_srb;
	/* Win8 extensions */
	uint16_t		 _reserved;
	uint8_t			 cmd_qtag;
	uint8_t			 cmd_qaction;
	uint32_t		 cmd_srbflags;
	uint32_t		 cmd_timeout;
	uint32_t		 cmd_qsortkey;
} __packed;

#define HVS_CMD_SIZE			 64

union hvs_cmd {
	struct hvs_cmd_hdr	 cmd_hdr;
	struct hvs_cmd_ver	 ver;
	struct hvs_cmd_chp	 chp;
	struct hvs_cmd_io	 io;
	uint8_t			 pad[HVS_CMD_SIZE];
} __packed;

/*
 * The SCSI layer sends one command at a time to a disk. The rings have room
 * for all that HVS_NCCB requests need.
 */
#define HVS_RING_SIZE			 (4 * PAGE_SIZE)
#define HVS_NCCB			 8
#define HVS_MAXPHYS			 65536
#define HVS_MAX_SGE			 (HVS_MAXPHYS / PAGE_SIZE + 1)
#define HVS_MAX_UNITS			 64	/* of a SCSI controller */

/* How long the host may take to answer while a controller is set up */
#define HVS_INIT_TIMEOUT		 10000000	/* us */

struct hvs_ccb {
	struct hvs_ccb		*ccb_next;
	union hvs_cmd		 ccb_rsp;   /* response */
	sem_id			 ccb_done;
	struct {
		struct vmbus_gpa_range	 range;
		uint64_t		 page[HVS_MAX_SGE];
	} __packed		 ccb_sgl;
};

struct hvs_softc {
	struct hvs_softc	*sc_next;
	const VMBus_bus_s	*sc_hv;
	struct hv_channel	*sc_chan;
	SCSI_host_s		 sc_host;

	int			 sc_proto;
	struct hvs_chp		 sc_props;

	struct hvs_ccb		 sc_ccbs[HVS_NCCB];
	struct hvs_ccb		*sc_ccb_fq; /* free queue */
	SpinLock_s		 sc_ccb_fqlck;
	sem_id			 sc_ccb_free;

	int			 sc_bus;
	int			 sc_initiator;
	int			 sc_target; /* of the one disk, or -1 */
	int			 sc_ndisks; /* found by the scan */
};

static struct hvs_softc *hvs_hosts;
static SCSI_bus_s *hvs_scsibus;
static int hvs_device_id;

static struct hvs_ccb *
hvs_get_ccb(struct hvs_softc *sc)
{
	struct hvs_ccb *ccb;
	uint32_t flags;

	LOCK(sc->sc_ccb_free);
	flags = spinlock_disable(&sc->sc_ccb_fqlck);
	ccb = sc->sc_ccb_fq;
	sc->sc_ccb_fq = ccb->ccb_next;
	spinunlock_enable(&sc->sc_ccb_fqlck, flags);
	return (ccb);
}

static void
hvs_put_ccb(struct hvs_softc *sc, struct hvs_ccb *ccb)
{
	uint32_t flags;

	flags = spinlock_disable(&sc->sc_ccb_fqlck);
	ccb->ccb_next = sc->sc_ccb_fq;
	sc->sc_ccb_fq = ccb;
	spinunlock_enable(&sc->sc_ccb_fqlck, flags);
	UNLOCK(sc->sc_ccb_free);
}

/*
 * Sends a request with the data that ccb_sgl describes, npages of it, and
 * waits for the answer, which is in ccb_rsp then.
 */
static int
hvs_start(struct hvs_softc *sc, struct hvs_ccb *ccb, union hvs_cmd *cmd,
    int npages, bigtime_t timeout)
{
	uint64_t rid = ccb - sc->sc_ccbs;
	int rv;

	cmd->cmd_flags = VMBUS_CHANPKT_FLAG_RC;
	if (npages > 0)
		rv = sc->sc_hv->channel_send_prpl(sc->sc_chan,
		    &ccb->ccb_sgl.range, npages, cmd, HVS_CMD_SIZE, rid);
	else
		rv = sc->sc_hv->channel_send(sc->sc_chan, cmd, HVS_CMD_SIZE,
		    rid, VMBUS_CHANPKT_TYPE_INBAND, VMBUS_CHANPKT_FLAG_RC);
	if (rv != 0) {
		printk("hvs: failed to submit operation %x: %d\n",
		    cmd->cmd_op, rv);
		return (rv);
	}
	return (lock_semaphore(ccb->ccb_done, SEM_NOSIG, timeout));
}

static void
hvs_intr(void *xsc)
{
	struct hvs_softc *sc = xsc;
	struct hvs_ccb *ccb;
	union hvs_cmd cmd;
	uint64_t rid;
	uint32_t rlen;
	int rv;

	for (;;) {
		rv = sc->sc_hv->channel_recv(sc->sc_chan, &cmd, sizeof(cmd),
		    &rlen, &rid, 0);
		if (rv == -EAGAIN)
			return;		/* No more messages to process */
		if (rv != 0 || rlen != sizeof(cmd)) {
			printk("hvs: error %d while receiving a reply of %u "
			    "bytes\n", rv, rlen);
			continue;
		}

		switch (cmd.cmd_op) {
		case HVS_MSG_IODONE:
			if (rid >= HVS_NCCB) {
				printk("hvs: invalid response %#Lx\n", rid);
				continue;
			}
			ccb = &sc->sc_ccbs[rid];
			memcpy(&ccb->ccb_rsp, &cmd, sizeof(cmd));
			UNLOCK(ccb->ccb_done);
			break;
		case HVS_MSG_ENUMERATE:
			printk("hvs: the host has changed the disks\n");
			break;
		default:
			printk("hvs: operation %u is not implemented\n",
			    cmd.cmd_op);
		}
	}
}

/* Lists the pages of a command's data; returns how many they are */
static int
hvs_load(struct hvs_ccb *ccb, uint8_t *data, uint32_t datalen)
{
	uint8_t *page = data - ((uint32_t)data & (PAGE_SIZE - 1));
	uint64_t pa;
	int n;

	ccb->ccb_sgl.range.gpa_len = datalen;
	ccb->ccb_sgl.range.gpa_ofs = data - page;
	for (n = 0; page < data + datalen; n++, page += PAGE_SIZE) {
		if (get_kernel_physical_address(page, &pa) != 0)
			return (-EFAULT);
		ccb->ccb_sgl.page[n] = pa / PAGE_SIZE;
	}
	return (n);
}

static int
hvs_scsi_cmd(SCSI_cmd *xs)
{
	struct hvs_softc *sc = xs->psHost->pPrivate;
	struct hvs_ccb *ccb;
	union hvs_cmd cmd;
	struct hvs_cmd_io *io = &cmd.io;
	struct hvs_srb *srb = &io->cmd_srb;
	int iostatus, npages, rv;

	xs->nResult = SCSI_ERROR << 16;
	if (xs->nLun != 0)
		return (-ENODEV);
	if (xs->nCmdLen > MAX_SRB_DATA || xs->nRequestSize > HVS_MAXPHYS)
		return (-EINVAL);

	memset(&cmd, 0, sizeof(cmd));

	srb->srb_initiator = sc->sc_initiator;
	srb->srb_bus = sc->sc_bus;
	if (sc->sc_target >= 0)
		srb->srb_target = sc->sc_target;
	else
		srb->srb_lun = xs->nDevice;

	srb->srb_cdblen = xs->nCmdLen;
	memcpy(srb->srb_data, xs->nCmd, xs->nCmdLen);

	switch (xs->nDirection) {
	case SCSI_DATA_READ:
		srb->srb_direction = SRB_DATA_READ;
		io->cmd_srbflags = SRB_FLAGS_DATA_IN;
		break;
	case SCSI_DATA_WRITE:
		srb->srb_direction = SRB_DATA_WRITE;
		io->cmd_srbflags = SRB_FLAGS_DATA_OUT;
		break;
	default:
		srb->srb_direction = SRB_DATA_NONE;
		io->cmd_srbflags = SRB_FLAGS_NO_DATA_TRANSFER;
		break;
	}

	if (srb->srb_direction != SRB_DATA_NONE)
		srb->srb_datalen = xs->nRequestSize;

	if (sc->sc_proto >= HVS_PROTO_VERSION_WIN8) {
		srb->srb_reqlen = sizeof(*io);
		srb->srb_senselen = SENSE_DATA_LEN;
	} else {
		io->cmd_srbflags = 0;
		srb->srb_reqlen = sizeof(struct hvs_cmd_hdr) +
		    sizeof(struct hvs_srb);
		srb->srb_senselen = SENSE_DATA_LEN_WIN7;
	}

	cmd.cmd_op = HVS_REQ_SCSIIO;

	ccb = hvs_get_ccb(sc);
	npages = 0;
	if (srb->srb_datalen > 0)
		npages = hvs_load(ccb, xs->pRequestBuffer, srb->srb_datalen);
	if (npages < 0)
		rv = npages;
	else {
		/*
		 * No time limit: the host uses the caller's memory until it
		 * answers, and a busy host can take long.
		 */
		rv = hvs_start(sc, ccb, &cmd, npages, INFINITE_TIMEOUT);
	}
	if (rv != 0) {
		hvs_put_ccb(sc, ccb);
		return (rv);
	}

	srb = &ccb->ccb_rsp.io.cmd_srb;
	iostatus = srb->srb_iostatus &
	    ~(SRB_STATUS_AUTOSENSE_VALID | SRB_STATUS_QUEUE_FROZEN);
	/* Less data than asked for, as for an inquiry, is no error */
	if (srb->srb_scsistatus == 0 && (iostatus == SRB_STATUS_SUCCESS ||
	    iostatus == SRB_STATUS_DATA_OVERRUN))
		xs->nResult = 0;
	else {
		xs->nResult = (SCSI_ERROR << 16) | srb->srb_scsistatus;
		if (srb->srb_iostatus & SRB_STATUS_AUTOSENSE_VALID)
			memcpy(xs->s.nSense, srb->srb_data,
			    min(srb->srb_senselen, MAX_SRB_DATA));
	}

	hvs_put_ccb(sc, ccb);

	/* The host answers for a unit without a disk too, and says so here */
	if (xs->nResult == 0 && xs->nCmd[0] == SCSI_INQUIRY) {
		if ((xs->pRequestBuffer[0] & 0xe0) != 0)
			return (-ENODEV);
		sc->sc_ndisks++;
	}
	return (0);
}

/* A step of the setup. The answer is in ccb_rsp */
static int
hvs_request(struct hvs_softc *sc, struct hvs_ccb *ccb, union hvs_cmd *cmd,
    int op)
{
	int rv;

	cmd->cmd_op = op;
	rv = hvs_start(sc, ccb, cmd, 0, HVS_INIT_TIMEOUT);
	if (rv != 0)
		printk("hvs: no answer to request %#x: %d\n", op, rv);
	else if (ccb->ccb_rsp.cmd_status != 0)
		rv = -EIO;
	return (rv);
}

static int
hvs_connect(struct hvs_softc *sc)
{
	static const uint16_t protos[] = {
		HVS_PROTO_VERSION_WIN10,
		HVS_PROTO_VERSION_WIN8_1,
		HVS_PROTO_VERSION_WIN8,
		HVS_PROTO_VERSION_WIN7,
		HVS_PROTO_VERSION_WIN6
	};
	union hvs_cmd cmd;
	struct hvs_ccb *ccb;
	int i, rv;

	ccb = hvs_get_ccb(sc);

	/* Begin initialization */
	memset(&cmd, 0, sizeof(cmd));
	rv = hvs_request(sc, ccb, &cmd, HVS_REQ_STARTINIT);
	if (rv != 0)
		goto out;

	/* Negotiate protocol version */
	for (i = 0; i < (int)(sizeof(protos) / sizeof(protos[0])); i++) {
		cmd.ver.cmd_ver = protos[i];
		rv = hvs_request(sc, ccb, &cmd, HVS_REQ_QUERYPROTO);
		if (rv == 0) {
			sc->sc_proto = protos[i];
			break;
		}
		if (rv != -EIO)
			goto out;
	}
	if (rv != 0)
		goto out;

	/* Query channel properties */
	memset(&cmd, 0, sizeof(cmd));
	rv = hvs_request(sc, ccb, &cmd, HVS_REQ_QUERYPROPS);
	if (rv != 0)
		goto out;
	sc->sc_bus = ccb->ccb_rsp.chp.cmd_chp.chp_path;
	sc->sc_initiator = ccb->ccb_rsp.chp.cmd_chp.chp_target;

	/* Finish initialization */
	memset(&cmd, 0, sizeof(cmd));
	rv = hvs_request(sc, ccb, &cmd, HVS_REQ_FINISHINIT);
 out:
	hvs_put_ccb(sc, ccb);
	return (rv);
}

static int
hvs_get_device_id(void)
{
	return (hvs_device_id);
}

static char *
hvs_get_name(void)
{
	return ("Hyper-V");
}

static int
hvs_get_max_zero(void)
{
	return (0);
}

static int
hvs_get_max_unit(void)
{
	return (HVS_MAX_UNITS - 1);
}

static void
hvs_free(struct hvs_softc *sc)
{
	int i;

	for (i = 0; i < HVS_NCCB; i++) {
		if (sc->sc_ccbs[i].ccb_done > 0)
			delete_semaphore(sc->sc_ccbs[i].ccb_done);
	}
	if (sc->sc_ccb_free > 0)
		delete_semaphore(sc->sc_ccb_free);
	kfree(sc);
}

static void
hvs_attach(const VMBus_bus_s *bus, struct hv_channel *chan)
{
	struct hvs_softc *sc;
	int i, rv;

	sc = kmalloc(sizeof(*sc), MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAIL);
	if (sc == NULL)
		return;
	sc->sc_hv = bus;
	sc->sc_chan = chan;
	/* The instance of the channel of an IDE disk names the disk */
	sc->sc_target = -1;
	if (strcmp(chan->ch_ident, "ide") == 0)
		sc->sc_target = chan->ch_inst.data[4];
	spinlock_init(&sc->sc_ccb_fqlck, "hvs_ccb");
	sc->sc_ccb_free = create_semaphore("hvs_ccb", HVS_NCCB, 0);
	rv = sc->sc_ccb_free;
	for (i = 0; i < HVS_NCCB && rv >= 0; i++) {
		sc->sc_ccbs[i].ccb_done = create_semaphore("hvs_done", 0, 0);
		rv = sc->sc_ccbs[i].ccb_done;
		sc->sc_ccbs[i].ccb_next = sc->sc_ccb_fq;
		sc->sc_ccb_fq = &sc->sc_ccbs[i];
	}
	if (rv < 0) {
		hvs_free(sc);
		return;
	}

	rv = bus->channel_open(chan, HVS_RING_SIZE, &sc->sc_props,
	    sizeof(sc->sc_props), hvs_intr, sc);
	if (rv != 0) {
		printk("hvs: failed to open channel %u: %d\n", chan->ch_id,
		    rv);
		hvs_free(sc);
		return;
	}
	rv = hvs_connect(sc);
	if (rv != 0) {
		printk("hvs: failed to set up channel %u: %d\n", chan->ch_id,
		    rv);
		bus->channel_close(chan);
		hvs_free(sc);
		return;
	}
	printk("hvs: channel %u: %s, protocol %u.%u\n", chan->ch_id,
	    chan->ch_ident, (sc->sc_proto >> 8) & 0xff, sc->sc_proto & 0xff);

	sc->sc_host.pPrivate = sc;
	sc->sc_host.get_device_id = hvs_get_device_id;
	sc->sc_host.get_name = hvs_get_name;
	sc->sc_host.get_max_channel = hvs_get_max_zero;
	sc->sc_host.get_max_device = sc->sc_target >= 0 ? hvs_get_max_zero :
	    hvs_get_max_unit;
	sc->sc_host.queue_command = hvs_scsi_cmd;
	hvs_scsibus->scan_host(&sc->sc_host);
	if (sc->sc_ndisks == 0) {
		/* An open channel keeps the IDE driver away from its disk */
		bus->channel_close(chan);
		hvs_free(sc);
		return;
	}
	sc->sc_next = hvs_hosts;
	hvs_hosts = sc;
}

status_t
device_init(int nDeviceID)
{
	static const char *const idents[] = { "ide", "scsi" };
	const VMBus_bus_s *bus;
	struct hv_channel *chan;
	int i, n;

	bus = get_busmanager(VMBUS_BUS_NAME, VMBUS_BUS_VERSION);
	hvs_scsibus = get_busmanager(SCSI_BUS_NAME, SCSI_BUS_VERSION);
	if (bus == NULL || hvs_scsibus == NULL)
		return (-ENODEV);

	hvs_device_id = nDeviceID;
	for (i = 0; i < 2; i++) {
		for (n = 0; (chan = bus->get_channel(idents[i], n)) != NULL;
		    n++)
			hvs_attach(bus, chan);
	}
	return (hvs_hosts != NULL ? 0 : -ENODEV);
}

status_t
device_uninit(int nDeviceID)
{
	struct hvs_softc *sc;

	while ((sc = hvs_hosts) != NULL) {
		hvs_hosts = sc->sc_next;
		hvs_scsibus->remove_host(&sc->sc_host);
		sc->sc_hv->channel_close(sc->sc_chan);
		hvs_free(sc);
	}
	return (0);
}
