/*	$NetBSD: vmbusic.c,v 1.2 2019/10/01 18:00:08 chs Exp $	*/
/*-
 * Copyright (c) 2014,2016 Microsoft Corp.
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

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/malloc.h>
#include <macros.h>

#include "vmbusicreg.h"
#include "vmbusicvar.h"

#define VMBUS_IC_BRSIZE		(4 * PAGE_SIZE)
#define VMBUS_IC_BUFSIZE	PAGE_SIZE	/* longer than any message */

#define VMBUS_IC_VERCNT         2
#define VMBUS_IC_NEGOSZ		\
    offsetof(struct vmbus_icmsg_negotiate, ic_ver[VMBUS_IC_VERCNT])

/* Chooses versions among those that the host offers, as the answer */
static int
vmbusic_negotiate(struct vmbusic_softc *sc, void *data, uint32_t *dlen0)
{
	const uint32_t fw_ver = VMBUS_IC_FWVER, msg_ver = sc->sc_msgver;
	struct vmbus_icmsg_negotiate *nego;
	uint32_t sel_fw_ver = 0, sel_msg_ver = 0;
	int i, cnt, dlen = *dlen0;
	bool has_fw_ver, has_msg_ver;

	/*
	 * Preliminary message verification.
	 */
	if (dlen < sizeof(*nego)) {
		printk("vmbus: truncated ic negotiate, len %d\n",
		    dlen);
		return -EINVAL;
	}
	nego = data;

	if (nego->ic_fwver_cnt == 0) {
		printk("vmbus: ic negotiate does not contain "
		    "framework version %u\n", nego->ic_fwver_cnt);
		return -EINVAL;
	}
	if (nego->ic_msgver_cnt == 0) {
		printk("vmbus: ic negotiate does not contain "
		    "message version %u\n", nego->ic_msgver_cnt);
		return -EINVAL;
	}

	cnt = nego->ic_fwver_cnt + nego->ic_msgver_cnt;
	if (dlen < offsetof(struct vmbus_icmsg_negotiate, ic_ver[cnt])) {
		printk("vmbus: ic negotiate does not contain "
		    "versions %d\n", dlen);
		return -EINVAL;
	}

	/*
	 * Find the best match framework version.
	 */
	has_fw_ver = false;
	for (i = 0; i < nego->ic_fwver_cnt; ++i) {
		if (VMBUS_ICVER_LE(nego->ic_ver[i], fw_ver)) {
			if (!has_fw_ver) {
				sel_fw_ver = nego->ic_ver[i];
				has_fw_ver = true;
			} else if (VMBUS_ICVER_GT(nego->ic_ver[i],
			    sel_fw_ver)) {
				sel_fw_ver = nego->ic_ver[i];
			}
		}
	}
	if (!has_fw_ver) {
		printk("vmbus: failed to select framework "
		    "version\n");
		return -EOPNOTSUPP;
	}

	/*
	 * Find the best match message version.
	 */
	has_msg_ver = false;
	for (i = nego->ic_fwver_cnt;
	    i < nego->ic_fwver_cnt + nego->ic_msgver_cnt; ++i) {
		if (VMBUS_ICVER_LE(nego->ic_ver[i], msg_ver)) {
			if (!has_msg_ver) {
				sel_msg_ver = nego->ic_ver[i];
				has_msg_ver = true;
			} else if (VMBUS_ICVER_GT(nego->ic_ver[i],
			    sel_msg_ver)) {
				sel_msg_ver = nego->ic_ver[i];
			}
		}
	}
	if (!has_msg_ver) {
		printk("vmbus: failed to select message version\n");
		return -EOPNOTSUPP;
	}

	/* One framework version. */
	nego->ic_fwver_cnt = 1;
	nego->ic_ver[0] = sel_fw_ver;

	/* One message version. */
	nego->ic_msgver_cnt = 1;
	nego->ic_ver[1] = sel_msg_ver;

	/* Update data size. */
	nego->ic_hdr.ic_dsize = VMBUS_IC_NEGOSZ -
	    sizeof(struct vmbus_icmsg_hdr);

	/* Update total size, if necessary. */
	if (dlen < VMBUS_IC_NEGOSZ)
		*dlen0 = VMBUS_IC_NEGOSZ;

	return 0;
}

static void
vmbusic_channel_cb(void *arg)
{
	struct vmbusic_softc *sc = arg;
	struct vmbus_icmsg_hdr *hdr = sc->sc_buf;
	uint64_t rid;
	uint32_t rlen;
	int error;

	while ((error = hv_channel_recv(sc->sc_chan, sc->sc_buf,
	    VMBUS_IC_BUFSIZE, &rlen, &rid, 0)) != -EAGAIN) {
		if (error != 0 || rlen < sizeof(*hdr))
			continue;
		if (hdr->ic_type == VMBUS_ICMSG_TYPE_NEGOTIATE) {
			if (vmbusic_negotiate(sc, hdr, &rlen) != 0)
				continue;
		} else if (!sc->sc_message(hdr, rlen)) {
			printk("vmbus: %s: unhandled message type %u of %u "
			    "bytes\n", sc->sc_name, hdr->ic_type, rlen);
			continue;
		}

		hdr->ic_flags = VMBUS_ICMSG_FLAG_TRANSACTION |
		    VMBUS_ICMSG_FLAG_RESPONSE;
		error = hv_channel_send(sc->sc_chan, hdr, rlen, rid,
		    VMBUS_CHANPKT_TYPE_INBAND, 0);
		if (error != 0)
			printk("vmbus: %s: resp send failed: %d\n",
			    sc->sc_name, error);
		if (sc->sc_answered != NULL)
			sc->sc_answered();
	}
}

int
vmbusic_attach(struct vmbusic_softc *sc)
{
	int error;

	sc->sc_chan = hv_get_channel(sc->sc_name, 0);
	if (sc->sc_chan == NULL)
		return (-ENODEV);
	sc->sc_buf = kmalloc(VMBUS_IC_BUFSIZE, MEMF_KERNEL | MEMF_OKTOFAIL);
	if (sc->sc_buf == NULL)
		return (-ENOMEM);

	error = hv_channel_open(sc->sc_chan, VMBUS_IC_BRSIZE, NULL, 0,
	    vmbusic_channel_cb, sc);
	if (error != 0)
		kfree(sc->sc_buf);
	return (error);
}
