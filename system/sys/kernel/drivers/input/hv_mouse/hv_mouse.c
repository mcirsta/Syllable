/*
 *  The Syllable kernel
 *  The mouse of Hyper-V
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
 */

/*
 * The mouse is a channel of the VMBus. The host first agrees on the version
 * of the protocol, then describes the mouse as a USB one would, with a HID
 * report descriptor, and from then on sends a report for each move and
 * click. The descriptor is not read: HVMouseReport_s is what the one of
 * Windows 10 LTSC 2021 describes.
 *
 * Programs get the reports from /dev/input/pointer (<syllable/pointer.h>).
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/device.h>
#include <kernel/semaphore.h>
#include <kernel/spinlock.h>
#include <kernel/string.h>
#include <syllable/pointer.h>

#include "hypervreg.h"
#include "hypervvar.h"

#define HVM_VERSION		0x00020000	/* 2.0 */

#define HVM_RING_SIZE		( 4 * PAGE_SIZE )

/* How long the host may take to answer */
#define HVM_TIMEOUT		10000000	/* us */

/* Each message is in a packet, of this type */
#define HVM_PACKET_DATA		1

enum
{
	HVM_VERSION_REQUEST,
	HVM_VERSION_ANSWER,
	HVM_DEVICE_INFO,
	HVM_DEVICE_INFO_ACK,
	HVM_REPORT
};

typedef struct
{
	uint32 nPacketType;
	uint32 nPacketSize;		/* of what follows */
	uint32 nType;
	uint32 nSize;			/* of the data */
} __attribute__(( packed )) HVMouseHeader_s;

typedef struct
{
	uint8 nButtons;			/* 5 of them */
	uint16 nX;			/* 0 to 32767 */
	uint16 nY;
	int16 nWheel;
} __attribute__(( packed )) HVMouseReport_s;

typedef struct
{
	HVMouseHeader_s sHeader;
	union
	{
		struct
		{
			uint32 nVersion;
			uint8 nAccepted;
		} __attribute__(( packed )) sVersion;
		HVMouseReport_s sReport;
		uint8 anData[512];
	};
} __attribute__(( packed )) HVMouseMessage_s;

/* Events that are not read yet. One with the same buttons as the last one
   waiting takes its place, so the queue fills only with clicks. */
#define QUEUE_SIZE	64
static struct pointer_event g_asQueue[QUEUE_SIZE];
static int g_nFirst;
static int g_nCount;
static SpinLock_s g_sQueueLock = INIT_SPIN_LOCK( "hv_mouse_lock" );
static sem_id g_hQueueWait;

static const VMBus_bus_s *g_psBus;
static struct hv_channel *g_psChannel;
static HVMouseMessage_s g_sMessage;	/* only for the channel's handler */
static sem_id g_hReady;			/* the host has described the mouse */

static int hv_mouse_read( void *pNode, void *pCookie, off_t nPosition, void *pBuffer, size_t nSize )
{
	struct pointer_event sEvent;
	uint32 nFlags;
	int nError;

	if ( nSize != sizeof( sEvent ) )
	{
		return ( -EINVAL );
	}
	for ( ;; )
	{
		nFlags = spinlock_disable( &g_sQueueLock );
		if ( g_nCount > 0 )
		{
			break;
		}
		nError = spinunlock_and_suspend( g_hQueueWait, &g_sQueueLock, nFlags, INFINITE_TIMEOUT );
		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	sEvent = g_asQueue[g_nFirst];
	g_nFirst = ( g_nFirst + 1 ) % QUEUE_SIZE;
	g_nCount--;
	spinunlock_enable( &g_sQueueLock, nFlags );
	memcpy( pBuffer, &sEvent, sizeof( sEvent ) );
	return ( sizeof( sEvent ) );
}

static DeviceOperations_s g_sOperations = {
	.read = hv_mouse_read
};

static void hv_mouse_report( const HVMouseReport_s * psReport )
{
	struct pointer_event sEvent;
	struct pointer_event *psLast = NULL;
	uint32 nFlags;

	sEvent.pe_nX = psReport->nX;
	sEvent.pe_nY = psReport->nY;
	sEvent.pe_nButtons = psReport->nButtons;
	sEvent.pe_nWheel = psReport->nWheel;
	sEvent.pe_nReserved = 0;

	nFlags = spinlock_disable( &g_sQueueLock );
	if ( g_nCount > 0 )
	{
		psLast = &g_asQueue[( g_nFirst + g_nCount - 1 ) % QUEUE_SIZE];
	}
	if ( psLast != NULL && psLast->pe_nButtons == sEvent.pe_nButtons )
	{
		sEvent.pe_nWheel += psLast->pe_nWheel;
		*psLast = sEvent;
	}
	else if ( g_nCount < QUEUE_SIZE )
	{
		/* a full queue drops the event: nobody has read for a while */
		g_asQueue[( g_nFirst + g_nCount ) % QUEUE_SIZE] = sEvent;
		g_nCount++;
	}
	wakeup_sem( g_hQueueWait, false );
	spinunlock_enable( &g_sQueueLock, nFlags );
}

/* Sends a message with nSize bytes of data behind its header */
static int hv_mouse_send( HVMouseHeader_s * psHeader, uint32 nType, uint32 nSize )
{
	psHeader->nPacketType = HVM_PACKET_DATA;
	psHeader->nPacketSize = 2 * sizeof( uint32 ) + nSize;
	psHeader->nType = nType;
	psHeader->nSize = nSize;
	return ( g_psBus->channel_send( g_psChannel, psHeader, sizeof( *psHeader ) + nSize, 0, VMBUS_CHANPKT_TYPE_INBAND, 0 ) );
}

/* Runs on the kernel's thread for deferred work */
static void hv_mouse_receive( void *pData )
{
	HVMouseMessage_s *psMessage = &g_sMessage;
	struct
	{
		HVMouseHeader_s sHeader;
		uint8 nReserved;
	} __attribute__(( packed )) sAck;
	uint64 nID;
	uint32 nSize;
	int nError;

	for ( ;; )
	{
		nError = g_psBus->channel_recv( g_psChannel, psMessage, sizeof( *psMessage ), &nSize, &nID, 0 );
		if ( nError == -EAGAIN )
		{
			return;
		}
		if ( nError != 0 || nSize < sizeof( HVMouseHeader_s ) || psMessage->sHeader.nPacketType != HVM_PACKET_DATA )
		{
			continue;
		}
		nSize -= sizeof( HVMouseHeader_s );

		switch ( psMessage->sHeader.nType )
		{
		case HVM_VERSION_ANSWER:
			if ( nSize < sizeof( psMessage->sVersion ) || psMessage->sVersion.nAccepted == 0 )
			{
				printk( "hv_mouse: the host does not take version %x\n", HVM_VERSION );
			}
			break;
		case HVM_DEVICE_INFO:
			memset( &sAck, 0, sizeof( sAck ) );
			nError = hv_mouse_send( &sAck.sHeader, HVM_DEVICE_INFO_ACK, 1 );
			if ( nError != 0 )
			{
				printk( "hv_mouse: no acknowledgement sent: %d\n", nError );
			}
			UNLOCK( g_hReady );
			break;
		case HVM_REPORT:
			if ( psMessage->sHeader.nSize >= sizeof( HVMouseReport_s ) && nSize >= sizeof( HVMouseReport_s ) )
			{
				hv_mouse_report( &psMessage->sReport );
			}
			break;
		}
	}
}

status_t device_init( int nDeviceID )
{
	struct
	{
		HVMouseHeader_s sHeader;
		uint32 nVersion;
	} __attribute__(( packed )) sRequest;
	int nError;

	g_psBus = get_busmanager( VMBUS_BUS_NAME, VMBUS_BUS_VERSION );
	if ( g_psBus == NULL )
	{
		return ( -ENODEV );
	}
	g_psChannel = g_psBus->get_channel( "mouse", 0 );
	if ( g_psChannel == NULL )
	{
		return ( -ENODEV );
	}

	g_hQueueWait = create_semaphore( "hv_mouse_wait", 0, 0 );
	g_hReady = create_semaphore( "hv_mouse_ready", 0, 0 );
	if ( g_hQueueWait < 0 || g_hReady < 0 )
	{
		nError = -ENOMEM;
		goto error;
	}
	nError = g_psBus->channel_open( g_psChannel, HVM_RING_SIZE, NULL, 0, hv_mouse_receive, NULL );
	if ( nError != 0 )
	{
		goto error;
	}
	sRequest.nVersion = HVM_VERSION;
	nError = hv_mouse_send( &sRequest.sHeader, HVM_VERSION_REQUEST, sizeof( uint32 ) );
	if ( nError == 0 )
	{
		nError = lock_semaphore( g_hReady, SEM_NOSIG, HVM_TIMEOUT );
	}
	if ( nError == 0 )
	{
		nError = create_device_node( nDeviceID, -1, "input/pointer", &g_sOperations, NULL );
	}
	if ( nError < 0 )
	{
		g_psBus->channel_close( g_psChannel );
		goto error;
	}
	return ( 0 );

error:
	printk( "hv_mouse: not started: %d\n", nError );
	if ( g_hQueueWait >= 0 )
	{
		delete_semaphore( g_hQueueWait );
	}
	if ( g_hReady >= 0 )
	{
		delete_semaphore( g_hReady );
	}
	return ( nError );
}

status_t device_uninit( int nDeviceID )
{
	g_psBus->channel_close( g_psChannel );
	delete_semaphore( g_hQueueWait );
	delete_semaphore( g_hReady );
	return ( 0 );
}
