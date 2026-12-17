/*
 *  The Syllable kernel
 *  The screen of Hyper-V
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
 * The screen is a channel of the VMBus, and its memory that of the PCI
 * video card which a Generation 1 machine has too. On the channel the host
 * is told where that memory is, the mode, and which part of the screen has
 * changed. It goes on showing the last mode when the channel is closed, so
 * the one that the boot loader set, in which the console draws, is set
 * again first. The channel is open only while a program has the device
 * open, besides a moment at the start, in which the host is asked for its
 * modes.
 *
 * Programs use /dev/graphics/hv_video (<syllable/hv_video.h>).
 */

#include <posix/errno.h>
#include <posix/ioctls.h>
#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/multiboot.h>
#include <kernel/areas.h>
#include <kernel/device.h>
#include <kernel/pci.h>
#include <kernel/semaphore.h>
#include <kernel/spinlock.h>
#include <kernel/string.h>
#include <atheos/device.h>
#include <syllable/hv_video.h>

#include <macros.h>

#include "hypervreg.h"
#include "hypervvar.h"

#define HVV_VERSION		( ( 5 << 16 ) | 3 )	/* 3.5, of Windows 10 */

#define HVV_RING_SIZE		( 16 * PAGE_SIZE )

/* How long the host may take to answer */
#define HVV_TIMEOUT		10000000	/* us */

#define HVV_PCI_VENDOR		0x1414		/* Microsoft */
#define HVV_PCI_DEVICE		0x5353

#define HVV_BYTES_PER_PIXEL	4

#define HVV_UNSEEN_PIXEL	0x01010100	/* alpha, red, green, blue */

/* Each message is in a packet, of this type */
#define HVV_PACKET_DATA		1

enum
{
	HVV_VERSION_REQUEST = 1,
	HVV_VERSION_ANSWER,
	HVV_MEMORY,
	HVV_MEMORY_ACK,
	HVV_SITUATION,
	HVV_SITUATION_ACK,
	HVV_POINTER_POSITION,
	HVV_POINTER_SHAPE,
	HVV_FEATURES,
	HVV_CHANGED,
	HVV_MODES_REQUEST = 13,
	HVV_MODES_ANSWER
};

typedef struct
{
	uint32 nPacketType;
	uint32 nPacketSize;		/* of what follows */
	uint32 nType;
	uint32 nSize;			/* the same */
} __attribute__(( packed )) HVVideoHeader_s;

typedef struct
{
	HVVideoHeader_s sHeader;
	union
	{
		uint32 nVersion;		/* HVV_VERSION_REQUEST */
		uint8 nMaxModes;		/* HVV_MODES_REQUEST */
		struct
		{
			uint32 nVersion;
			uint8 nAccepted;
			uint8 nMaxOutputs;
		} __attribute__(( packed )) sVersion;
		struct
		{
			uint8 anMonitor[128];	/* as a monitor describes itself */
			uint8 nModes;
			uint8 nDefault;
			uint8 nStandard;
			struct hv_video_mode asModes[HV_VIDEO_MAX_MODES];
		} __attribute__(( packed )) sModes;
		struct
		{
			uint64 nContext;	/* comes back in the answer */
			uint8 nGiven;		/* nAddress is */
			uint64 nAddress;
		} __attribute__(( packed )) sMemory;
		struct
		{
			uint64 nContext;
			uint8 nOutputs;
			uint8 nActive;
			uint32 nOffset;
			uint8 nBitsPerPixel;
			uint32 nWidth;
			uint32 nHeight;
			uint32 nPitch;
		} __attribute__(( packed )) sSituation;
		struct
		{
			uint8 nVisible;
			uint8 nOutput;
			int32 nX;
			int32 nY;
		} __attribute__(( packed )) sPosition;
		struct
		{
			uint8 nPart;		/* 0xff for the last one */
			uint8 nColors;
			uint32 nWidth;
			uint32 nHeight;
			uint32 nHotX;
			uint32 nHotY;
			uint32 nPixel;
		} __attribute__(( packed )) sShape;
		struct
		{
			uint8 nChanged;		/* the host wants these messages */
			uint8 nPosition;
			uint8 nShape;
			uint8 nSituation;
		} __attribute__(( packed )) sFeatures;
		struct
		{
			uint8 nOutput;
			uint8 nCount;
			struct hv_video_rect sRect;
		} __attribute__(( packed )) sChanged;
	};
} __attribute__(( packed )) HVVideoMessage_s;

/* What the host shows */
typedef struct
{
	uint32 nWidth;
	uint32 nHeight;
	uint32 nPitch;
} HVVideoMode_s;

#define HVV_DATA_SIZE( member )	sizeof( ( ( HVVideoMessage_s * )0 )->member )

static const VMBus_bus_s *g_psBus;
static struct hv_channel *g_psChannel;
static struct hv_video_info g_sInfo;

static sem_id g_hMutex;			/* open, close and the messages with an answer */
static bool g_bOpen;
static sem_id g_hAnswer;

static HVVideoMessage_s g_sMessage;	/* only for the channel's handler */

/* What the channel's handler shares with the programs */
static SpinLock_s g_sLock = INIT_SPIN_LOCK( "hv_video_lock" );
static uint32 g_nAwaited;		/* the type of the answer that is waited for */
static bool g_bChangedWanted;
static HVVideoMode_s g_sMode;		/* 0 by 0 before the first one is set */

/* Sends a message with nSize bytes of data */
static int hvv_send( HVVideoMessage_s * psMessage, uint32 nType, uint32 nSize )
{
	psMessage->sHeader.nPacketType = HVV_PACKET_DATA;
	psMessage->sHeader.nPacketSize = 2 * sizeof( uint32 ) + nSize;
	psMessage->sHeader.nType = nType;
	psMessage->sHeader.nSize = 2 * sizeof( uint32 ) + nSize;
	return ( g_psBus->channel_send( g_psChannel, psMessage, sizeof( HVVideoHeader_s ) + nSize, 0, VMBUS_CHANPKT_TYPE_INBAND, 0 ) );
}

/* The same, and waits for the answer of the type nAnswer */
static int hvv_ask( HVVideoMessage_s * psMessage, uint32 nType, uint32 nSize, uint32 nAnswer )
{
	uint32 nFlags;
	int nError;

	nFlags = spinlock_disable( &g_sLock );
	g_nAwaited = nAnswer;
	spinunlock_enable( &g_sLock, nFlags );

	nError = hvv_send( psMessage, nType, nSize );
	if ( nError == 0 )
	{
		nError = lock_semaphore( g_hAnswer, SEM_NOSIG, HVV_TIMEOUT );
	}
	if ( nError != 0 )
	{
		bool bAnswered;

		nFlags = spinlock_disable( &g_sLock );
		bAnswered = ( g_nAwaited == 0 );
		g_nAwaited = 0;
		spinunlock_enable( &g_sLock, nFlags );
		if ( bAnswered )
		{
			/* it came just now */
			nError = lock_semaphore( g_hAnswer, SEM_NOSIG, 0 );
		}
	}
	if ( nError != 0 )
	{
		printk( "hv_video: no answer to message %u: %d\n", nType, nError );
	}
	return ( nError );
}

static void hvv_answer( uint32 nType )
{
	uint32 nFlags = spinlock_disable( &g_sLock );

	if ( g_nAwaited == nType )
	{
		g_nAwaited = 0;
		UNLOCK( g_hAnswer );
	}
	spinunlock_enable( &g_sLock, nFlags );
}

static void hvv_fill_situation( HVVideoMessage_s * psMessage, const HVVideoMode_s * psMode )
{
	memset( psMessage, 0, sizeof( *psMessage ) );
	psMessage->sSituation.nOutputs = 1;
	psMessage->sSituation.nActive = 1;
	psMessage->sSituation.nBitsPerPixel = 8 * HVV_BYTES_PER_PIXEL;
	psMessage->sSituation.nWidth = psMode->nWidth;
	psMessage->sSituation.nHeight = psMode->nHeight;
	psMessage->sSituation.nPitch = psMode->nPitch;
}

static int hvv_send_changed( const struct hv_video_rect *psRect )
{
	HVVideoMessage_s sMessage;

	sMessage.sChanged.nOutput = 0;
	sMessage.sChanged.nCount = 1;
	sMessage.sChanged.sRect = *psRect;
	return ( hvv_send( &sMessage, HVV_CHANGED, HVV_DATA_SIZE( sChanged ) ) );
}

static int hvv_send_all_changed( const HVVideoMode_s * psMode )
{
	struct hv_video_rect sRect = { 0, 0, psMode->nWidth, psMode->nHeight };

	return ( hvv_send_changed( &sRect ) );
}

/* The application server draws the pointer itself, so the host's is to be
   unseen. The host draws a dot for one that is not visible, and for a pixel
   that is all 0, so it gets a visible pointer of one pixel that is all but
   transparent. */
static void hvv_hide_pointer( void )
{
	HVVideoMessage_s sMessage;

	memset( &sMessage, 0, sizeof( sMessage ) );
	sMessage.sPosition.nVisible = 1;
	hvv_send( &sMessage, HVV_POINTER_POSITION, HVV_DATA_SIZE( sPosition ) );
	memset( &sMessage, 0, sizeof( sMessage ) );
	sMessage.sShape.nPart = 0xff;
	sMessage.sShape.nColors = 1;
	sMessage.sShape.nWidth = 1;
	sMessage.sShape.nHeight = 1;
	sMessage.sShape.nPixel = HVV_UNSEEN_PIXEL;
	hvv_send( &sMessage, HVV_POINTER_SHAPE, HVV_DATA_SIZE( sShape ) );
}

static HVVideoMode_s hvv_get_mode( void )
{
	HVVideoMode_s sMode;
	uint32 nFlags;

	nFlags = spinlock_disable( &g_sLock );
	sMode = g_sMode;
	spinunlock_enable( &g_sLock, nFlags );
	return ( sMode );
}

/* The host says what it wants to be told, for example when somebody opens
   the window of the machine. What it wants, it is told at once. */
static void hvv_set_features( const HVVideoMessage_s * psMessage )
{
	HVVideoMessage_s sMessage;
	HVVideoMode_s sMode;
	HVVideoMode_s sNewMode;
	uint32 nFlags;

	nFlags = spinlock_disable( &g_sLock );
	g_bChangedWanted = psMessage->sFeatures.nChanged != 0;
	spinunlock_enable( &g_sLock, nFlags );

	for ( sMode = hvv_get_mode(); sMode.nWidth != 0; sMode = sNewMode )
	{
		if ( psMessage->sFeatures.nSituation )
		{
			hvv_fill_situation( &sMessage, &sMode );
			hvv_send( &sMessage, HVV_SITUATION, HVV_DATA_SIZE( sSituation ) );
		}
		/* Whatever it wants: its own pointer is back when the window has
		   been closed and opened. */
		hvv_hide_pointer();
		if ( psMessage->sFeatures.nChanged )
		{
			hvv_send_all_changed( &sMode );
		}
		/* A program may have set another mode meanwhile, which the host
		   has then been told before this one. */
		sNewMode = hvv_get_mode();
		if ( memcmp( &sNewMode, &sMode, sizeof( sMode ) ) == 0 )
		{
			break;
		}
	}
}

static void hvv_set_modes( const HVVideoMessage_s * psMessage, uint32 nSize )
{
	uint32 nOffset = HVV_DATA_SIZE( sModes ) - HVV_DATA_SIZE( sModes.asModes );
	uint32 nCount = 0;
	uint32 i;

	if ( nSize < nOffset )
	{
		return;
	}
	nSize = min( ( nSize - nOffset ) / sizeof( struct hv_video_mode ), min( psMessage->sModes.nModes, HV_VIDEO_MAX_MODES ) );
	for ( i = 0; i < nSize; ++i )
	{
		struct hv_video_mode sMode = psMessage->sModes.asModes[i];

		if ( sMode.hm_nWidth == 0 || sMode.hm_nHeight == 0 || ( uint64 )sMode.hm_nWidth * sMode.hm_nHeight * HVV_BYTES_PER_PIXEL > g_sInfo.hi_nSize )
		{
			continue;
		}
		if ( i == psMessage->sModes.nDefault )
		{
			g_sInfo.hi_nDefault = nCount;
		}
		g_sInfo.hi_asModes[nCount++] = sMode;
	}
	g_sInfo.hi_nModes = nCount;
}

/* Runs on the kernel's thread for deferred work */
static void hvv_receive( void *pData )
{
	HVVideoMessage_s *psMessage = &g_sMessage;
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
		if ( nError != 0 || nSize < sizeof( HVVideoHeader_s ) || psMessage->sHeader.nPacketType != HVV_PACKET_DATA )
		{
			continue;
		}
		nSize -= sizeof( HVVideoHeader_s );

		switch ( psMessage->sHeader.nType )
		{
		case HVV_VERSION_ANSWER:
			if ( nSize < HVV_DATA_SIZE( sVersion ) || psMessage->sVersion.nAccepted == 0 )
			{
				printk( "hv_video: the host does not take version %x\n", HVV_VERSION );
				break;
			}
			hvv_answer( HVV_VERSION_ANSWER );
			break;
		case HVV_MODES_ANSWER:
			hvv_set_modes( psMessage, nSize );
			hvv_answer( HVV_MODES_ANSWER );
			break;
		case HVV_MEMORY_ACK:
		case HVV_SITUATION_ACK:
			hvv_answer( psMessage->sHeader.nType );
			break;
		case HVV_FEATURES:
			if ( nSize >= HVV_DATA_SIZE( sFeatures ) )
			{
				hvv_set_features( psMessage );
			}
			break;
		}
	}
}

/* Opens the channel and agrees on the version */
static int hvv_start( void )
{
	HVVideoMessage_s sMessage;
	int nError;

	g_bChangedWanted = false;
	memset( &g_sMode, 0, sizeof( g_sMode ) );
	nError = g_psBus->channel_open( g_psChannel, HVV_RING_SIZE, NULL, 0, hvv_receive, NULL );
	if ( nError != 0 )
	{
		return ( nError );
	}
	sMessage.nVersion = HVV_VERSION;
	nError = hvv_ask( &sMessage, HVV_VERSION_REQUEST, HVV_DATA_SIZE( nVersion ), HVV_VERSION_ANSWER );
	if ( nError != 0 )
	{
		g_psBus->channel_close( g_psChannel );
	}
	return ( nError );
}

static status_t hvv_open( void *pNode, uint32 nFlags, void **pCookie )
{
	HVVideoMessage_s sMessage;
	int nError;

	LOCK( g_hMutex );
	if ( g_bOpen )
	{
		nError = -EBUSY;
		goto out;
	}
	nError = hvv_start();
	if ( nError != 0 )
	{
		goto out;
	}
	memset( &sMessage, 0, sizeof( sMessage ) );
	sMessage.sMemory.nContext = g_sInfo.hi_nAddress;
	sMessage.sMemory.nGiven = 1;
	sMessage.sMemory.nAddress = g_sInfo.hi_nAddress;
	nError = hvv_ask( &sMessage, HVV_MEMORY, HVV_DATA_SIZE( sMemory ), HVV_MEMORY_ACK );
	if ( nError != 0 )
	{
		g_psBus->channel_close( g_psChannel );
		goto out;
	}
	g_bOpen = true;
out:
	UNLOCK( g_hMutex );
	return ( nError );
}

/* Has the host show a mode. g_hMutex is held. */
static int hvv_show( const HVVideoMode_s * psMode )
{
	HVVideoMessage_s sMessage;
	uint32 nFlags;
	int nError;

	nFlags = spinlock_disable( &g_sLock );
	g_sMode = *psMode;
	spinunlock_enable( &g_sLock, nFlags );

	hvv_fill_situation( &sMessage, psMode );
	nError = hvv_ask( &sMessage, HVV_SITUATION, HVV_DATA_SIZE( sSituation ), HVV_SITUATION_ACK );
	if ( nError != 0 )
	{
		return ( nError );
	}
	hvv_hide_pointer();
	return ( hvv_send_all_changed( psMode ) );
}

static status_t hvv_close( void *pNode, void *pCookie )
{
	BootFramebuffer_s sBoot;
	HVVideoMode_s sMode;

	LOCK( g_hMutex );
	if ( get_boot_framebuffer( &sBoot ) == 0 && sBoot.bf_nAddress == g_sInfo.hi_nAddress && sBoot.bf_nBpp == 8 * HVV_BYTES_PER_PIXEL )
	{
		sMode.nWidth = sBoot.bf_nWidth;
		sMode.nHeight = sBoot.bf_nHeight;
		sMode.nPitch = sBoot.bf_nPitch;
		hvv_show( &sMode );
	}
	g_psBus->channel_close( g_psChannel );
	g_bOpen = false;
	UNLOCK( g_hMutex );
	return ( 0 );
}

static int hvv_set_mode( const struct hv_video_mode *psMode )
{
	HVVideoMode_s sMode;
	uint32 i;
	int nError;

	for ( i = 0; i < g_sInfo.hi_nModes; ++i )
	{
		if ( g_sInfo.hi_asModes[i].hm_nWidth == psMode->hm_nWidth && g_sInfo.hi_asModes[i].hm_nHeight == psMode->hm_nHeight )
		{
			break;
		}
	}
	if ( i == g_sInfo.hi_nModes )
	{
		return ( -EINVAL );
	}
	sMode.nWidth = psMode->hm_nWidth;
	sMode.nHeight = psMode->hm_nHeight;
	sMode.nPitch = psMode->hm_nWidth * HVV_BYTES_PER_PIXEL;

	LOCK( g_hMutex );
	nError = hvv_show( &sMode );
	UNLOCK( g_hMutex );
	return ( nError );
}

static int hvv_changed( const struct hv_video_rect *psRect )
{
	struct hv_video_rect sRect = *psRect;
	HVVideoMode_s sMode;
	uint32 nFlags;
	bool bWanted;

	nFlags = spinlock_disable( &g_sLock );
	bWanted = g_bChangedWanted;
	sMode = g_sMode;
	spinunlock_enable( &g_sLock, nFlags );

	sRect.hr_nLeft = max( sRect.hr_nLeft, 0 );
	sRect.hr_nTop = max( sRect.hr_nTop, 0 );
	sRect.hr_nRight = min( sRect.hr_nRight, ( int32 )sMode.nWidth );
	sRect.hr_nBottom = min( sRect.hr_nBottom, ( int32 )sMode.nHeight );
	if ( bWanted == false || sRect.hr_nLeft >= sRect.hr_nRight || sRect.hr_nTop >= sRect.hr_nBottom )
	{
		return ( 0 );
	}
	return ( hvv_send_changed( &sRect ) );
}

static status_t hvv_ioctl( void *pNode, void *pCookie, uint32 nCommand, void *pArgs, bool bFromKernel )
{
	static const char zDriver[] = "hv_video";
	struct hv_video_mode sMode;
	struct hv_video_rect sRect;

	if ( bFromKernel )
	{
		return ( -EINVAL );
	}
	switch ( nCommand )
	{
	case IOCTL_GET_APPSERVER_DRIVER:
		return ( ( memcpy_to_user( pArgs, zDriver, sizeof( zDriver ) ) < 0 ) ? -EFAULT : 0 );
	case HV_VIDEO_GET_INFO:
		return ( ( memcpy_to_user( pArgs, &g_sInfo, sizeof( g_sInfo ) ) < 0 ) ? -EFAULT : 0 );
	case HV_VIDEO_SET_MODE:
		if ( memcpy_from_user( &sMode, pArgs, sizeof( sMode ) ) < 0 )
		{
			return ( -EFAULT );
		}
		return ( hvv_set_mode( &sMode ) );
	case HV_VIDEO_CHANGED:
		if ( memcpy_from_user( &sRect, pArgs, sizeof( sRect ) ) < 0 )
		{
			return ( -EFAULT );
		}
		return ( hvv_changed( &sRect ) );
	default:
		return ( -EINVAL );
	}
}

static DeviceOperations_s g_sOperations = {
	.open = hvv_open,
	.close = hvv_close,
	.ioctl = hvv_ioctl
};

/* Finds the video card's memory */
static int hvv_find_memory( void )
{
	PCI_bus_s *psPci = get_busmanager( PCI_BUS_NAME, PCI_BUS_VERSION );
	PCI_Info_s sInfo;
	uint32 nSize;
	int i;

	if ( psPci == NULL )
	{
		return ( -ENODEV );
	}
	for ( i = 0; psPci->get_pci_info( &sInfo, i ) == 0; ++i )
	{
		if ( sInfo.nVendorID != HVV_PCI_VENDOR || sInfo.nDeviceID != HVV_PCI_DEVICE )
		{
			continue;
		}
		g_sInfo.hi_nAddress = sInfo.u.h0.nBase0 & PCI_ADDRESS_MEMORY_32_MASK;
		psPci->write_pci_config( sInfo.nBus, sInfo.nDevice, sInfo.nFunction, PCI_BASE_REGISTERS, 4, ~0 );
		nSize = psPci->read_pci_config( sInfo.nBus, sInfo.nDevice, sInfo.nFunction, PCI_BASE_REGISTERS, 4 );
		psPci->write_pci_config( sInfo.nBus, sInfo.nDevice, sInfo.nFunction, PCI_BASE_REGISTERS, 4, sInfo.u.h0.nBase0 );
		g_sInfo.hi_nSize = ~( nSize & PCI_ADDRESS_MEMORY_32_MASK ) + 1;
		return ( ( g_sInfo.hi_nAddress != 0 && g_sInfo.hi_nSize != 0 ) ? 0 : -ENODEV );
	}
	return ( -ENODEV );
}

status_t device_init( int nDeviceID )
{
	HVVideoMessage_s sMessage;
	int nError;

	g_psBus = get_busmanager( VMBUS_BUS_NAME, VMBUS_BUS_VERSION );
	if ( g_psBus == NULL )
	{
		return ( -ENODEV );
	}
	g_psChannel = g_psBus->get_channel( "video", 0 );
	if ( g_psChannel == NULL || hvv_find_memory() != 0 )
	{
		return ( -ENODEV );
	}

	g_hMutex = create_semaphore( "hv_video_mutex", 1, SEM_RECURSIVE );
	g_hAnswer = create_semaphore( "hv_video_answer", 0, 0 );
	if ( g_hMutex < 0 || g_hAnswer < 0 )
	{
		nError = -ENOMEM;
		goto error;
	}
	nError = hvv_start();
	if ( nError != 0 )
	{
		goto error;
	}
	sMessage.nMaxModes = HV_VIDEO_MAX_MODES;
	nError = hvv_ask( &sMessage, HVV_MODES_REQUEST, HVV_DATA_SIZE( nMaxModes ), HVV_MODES_ANSWER );
	g_psBus->channel_close( g_psChannel );
	if ( nError == 0 && g_sInfo.hi_nModes == 0 )
	{
		nError = -ENODEV;
	}
	if ( nError == 0 )
	{
		nError = create_device_node( nDeviceID, -1, "graphics/hv_video", &g_sOperations, NULL );
	}
	if ( nError < 0 )
	{
		goto error;
	}
	printk( "hv_video: %u MB at %08x, %u modes\n", g_sInfo.hi_nSize / ( 1024 * 1024 ), g_sInfo.hi_nAddress, g_sInfo.hi_nModes );
	return ( 0 );

error:
	printk( "hv_video: not started: %d\n", nError );
	if ( g_hMutex >= 0 )
	{
		delete_semaphore( g_hMutex );
	}
	if ( g_hAnswer >= 0 )
	{
		delete_semaphore( g_hAnswer );
	}
	return ( nError );
}

status_t device_uninit( int nDeviceID )
{
	delete_semaphore( g_hMutex );
	delete_semaphore( g_hAnswer );
	return ( 0 );
}
