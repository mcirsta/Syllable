/*
 * Copyright (c) 2016 Mike Belopuhov <mike@esdenera.com>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

#ifndef _DEV_PV_HYPERVVAR_H_
#define _DEV_PV_HYPERVVAR_H_

/* #define HYPERV_DEBUG */

#ifdef HYPERV_DEBUG
#define DPRINTF(x...)		printf(x)
#else
#define DPRINTF(x...)
#endif

struct hv_softc;

/*
 * What the bus and its drivers share. A driver gets the VMBus_bus_s from
 * get_busmanager( VMBUS_BUS_NAME, VMBUS_BUS_VERSION ) and calls the
 * functions through it.
 */

#include <kernel/types.h>
#include <kernel/spinlock.h>
#include <kernel/deferred.h>

#include "hypervreg.h"

struct hv_ring_data {
	struct vmbus_bufring		*rd_ring;
	uint32_t			 rd_size;
	SpinLock_s			 rd_lock;
	uint32_t			 rd_prod;
	uint32_t			 rd_cons;
	uint32_t			 rd_dsize;
};

struct hv_channel {
	struct hv_channel		*ch_next;

	int				 ch_state;
#define  HV_CHANSTATE_OFFERED		  1
#define  HV_CHANSTATE_OPENED		  2
#define  HV_CHANSTATE_CLOSING		  3
	uint32_t			 ch_id;

	struct hv_guid			 ch_type;
	struct hv_guid			 ch_inst;
	const char			*ch_ident;

	void				*ch_ring;
	uint32_t			 ch_ring_gpadl;
	uint32_t			 ch_ring_size;

	struct hv_ring_data		 ch_wrd;
	struct hv_ring_data		 ch_rrd;

	void				(*ch_handler)(void *);
	void				*ch_ctx;
	DeferredWork_s			*ch_work;

	uint32_t			 ch_flags;
#define  CHF_MONITOR			  0x0001

	uint8_t				 ch_mgroup;
	uint8_t				 ch_mindex;
	uint32_t			 ch_connid;
};

#define VMBUS_BUS_NAME		"vmbus"
#define VMBUS_BUS_VERSION	1

typedef struct {
	/*
	 * The nth channel of a type, by the type's name in hyperv.c's list,
	 * or NULL. A driver opens it, which tells whether another has it.
	 */
	struct hv_channel *(*get_channel)(const char *ident, int n);

	/*
	 * The handler is called after the host has written to the channel,
	 * on the thread of <kernel/deferred.h>, whose rules hold for it. It
	 * reads until channel_recv() returns -EAGAIN.
	 */
	int	(*channel_open)(struct hv_channel *, uint32_t buflen,
		    void *udata, uint32_t udatalen, void (*handler)(void *),
		    void *arg);
	/* Not from a handler. No handler runs any more when it returns. */
	int	(*channel_close)(struct hv_channel *);

	/* These do not wait: -EAGAIN when the ring is full, or empty */
	int	(*channel_send)(struct hv_channel *, void *data,
		    uint32_t datalen, uint64_t rid, int type, uint32_t flags);
	int	(*channel_send_sgl)(struct hv_channel *, struct vmbus_gpa *,
		    uint32_t nsge, void *data, uint32_t datalen, uint64_t rid);
	/* One range of memory, with the numbers of its pages behind it */
	int	(*channel_send_prpl)(struct hv_channel *,
		    struct vmbus_gpa_range *, uint32_t npages, void *data,
		    uint32_t datalen, uint64_t rid);
	int	(*channel_recv)(struct hv_channel *, void *data,
		    uint32_t datalen, uint32_t *rlen, uint64_t *rid, int raw);

	/* Gives the host whole pages of kernel memory to use */
	int	(*handle_alloc)(struct hv_channel *, void *buffer,
		    uint32_t buflen, uint32_t *handle);
	int	(*handle_free)(struct hv_channel *, uint32_t handle);
} VMBus_bus_s;

/* The same for the services within the bus driver, vmbusic.c */
struct hv_channel *hv_get_channel(const char *, int);
int	hv_channel_open(struct hv_channel *, uint32_t, void *, uint32_t,
	    void (*)(void *), void *);
int	hv_channel_send(struct hv_channel *, void *, uint32_t, uint64_t, int,
	    uint32_t);
int	hv_channel_recv(struct hv_channel *, void *, uint32_t, uint32_t *,
	    uint64_t *, int);

#endif	/* _DEV_PV_HYPERVVAR_H_ */
