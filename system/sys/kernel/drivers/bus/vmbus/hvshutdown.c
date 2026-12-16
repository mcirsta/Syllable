/*	$NetBSD: hvshutdown.c,v 1.2 2019/03/01 08:17:51 nonaka Exp $	*/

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

#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/threads.h>
#include <atheos/power.h>

#include "vmbusicreg.h"
#include "vmbusicvar.h"

static bool hvshutdown_wanted;
static bool hvshutdown_started;

static bool
hvshutdown_message(struct vmbus_icmsg_hdr *hdr, uint32_t len)
{
	struct vmbus_icmsg_shutdown *msg = (struct vmbus_icmsg_shutdown *)hdr;

	if (hdr->ic_type != VMBUS_ICMSG_TYPE_SHUTDOWN ||
	    len < VMBUS_ICMSG_SHUTDOWN_SIZE_MIN)
		return (false);

	/* 1 is for programs not to be waited for, which we never do long */
	if (msg->ic_haltflags == 0 || msg->ic_haltflags == 1) {
		hdr->ic_status = VMBUS_ICMSG_STATUS_OK;
		hvshutdown_wanted = true;
	} else {
		printk("vmbus: unknown shutdown flags %#x\n",
		    msg->ic_haltflags);
		hdr->ic_status = VMBUS_ICMSG_STATUS_FAIL;
	}
	return (true);
}

static int
hvshutdown_thread(void *arg)
{
	apm_poweroff();
	return (0);
}

static void
hvshutdown_answered(void)
{
	thread_id thread;

	if (!hvshutdown_wanted || hvshutdown_started)
		return;
	printk("vmbus: the host asks for a shutdown\n");
	thread = spawn_kernel_thread("hvshutdown", hvshutdown_thread, 0, 0,
	    NULL);
	if (thread < 0)
		return;
	hvshutdown_started = true;
	wakeup_thread(thread, false);
}

struct vmbusic_softc hvshutdown = {
	.sc_name = "shutdown",
	.sc_msgver = VMBUS_IC_VERSION(3, 0),
	.sc_message = hvshutdown_message,
	.sc_answered = hvshutdown_answered,
};
