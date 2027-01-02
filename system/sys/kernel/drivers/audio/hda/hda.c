/*
 *
 *  hda.c - Intel HD Audio driver. Derived from the hda alsa driver
 * 
 *	Copyright(c) 2006 Arno Klenke
 *
 *  Copyright(c) 2004 Intel Corporation. All rights reserved.
 *
 *  Copyright (c) 2004 Takashi Iwai <tiwai@suse.de>
 *                     PeiSen Hou <pshou@realtek.com.tw>
 *
 *
 *
 *  This program is free software; you can redistribute it and/or modify it
 *  under the terms of the GNU General Public License as published by the Free
 *  Software Foundation; either version 2 of the License, or (at your option)
 *  any later version.
 *
 *  This program is distributed in the hope that it will be useful, but WITHOUT
 *  ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 *  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 *  more details.
 *
 *  You should have received a copy of the GNU General Public License along with
 *  this program; if not, write to the Free Software Foundation, Inc., 59
 *  Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
 
#include <posix/errno.h>

#include <kernel/malloc.h>
#include <kernel/string.h>
#include <kernel/stdlib.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/time.h>
#include <kernel/pci.h>
#include <kernel/irq.h>
#include <kernel/semaphore.h>
#include <kernel/signal.h>
#include <kernel/isa_io.h>
#include <macros.h>

#include "hda.h"

static PCI_bus_s *g_psBus;

#ifdef HDA_COMMAND_TEST
/* Only the disposable single-controller test image runs this sequence.
 * Discovery and normal release drivers never inject a fault. */
enum { NO_FAULT, MISSED_WAKE, UNREAD_REPLY, MISSING_REPLY, STUCK_CODEC };
#endif

struct audio_device
{
	int nVendorID;
	int nDeviceID;
	char *zVendorName;
	char *zDeviceName;
};

struct audio_device g_sDevices[] = {
	{0x8086, 0x2668, "Intel", "HD-Audio (ICH6)"},
	{0x8086, 0x27d8, "Intel", "HD-Audio (ICH7)"},
	{0x8086, 0x269a, "Intel", "HD-Audio (ESB2)"},
	{0x8086, 0x284b, "Intel", "HD-Audio (ICH8)"},
	{0x8086, 0x293e, "Intel", "HD-Audio (ICH9)"},
	{0x8086, 0x293f, "Intel", "HD-Audio (ICH9)"},
	{0x1002, 0x437b, "ATI", "HD-Audio (SB450)"},
	{0x1002, 0x4383, "ATI", "HD-Audio (SB600)"},
	{0x1002, 0x793b, "ATI", "HD-Audio (RS600 HDMI)"},
	{0x1002, 0x7919, "ATI", "HD-Audio (RS690 HDMI)"},
	{0x1106, 0x3288, "VIA", "HD-Audio"},
	{0x1039, 0x7502, "SiS", "HD-Audio"},
	{0x10b9, 0x5461, "ULI", "HD-Audio"},
	{0x10de, 0x026c, "nVIDIA", "HD-Audio (MCP51)"},
	{0x10de, 0x0371, "nVIDIA", "HD-Audio (MCP55)"},
	{0x10de, 0x03e4, "nVIDIA", "HD-Audio (MCP61)"},
	{0x10de, 0x03f0, "nVIDIA", "HD-Audio (MCP61)"},
	{0x10de, 0x044a, "nVIDIA", "HD-Audio (MCP65)"},
	{0x10de, 0x044b, "nVIDIA", "HD-Audio (MCP65)"},
	{0x10de, 0x055c, "nVIDIA", "HD-Audio (MCP67)"},
	{0x10de, 0x055d, "nVIDIA", "HD-Audio (MCP67)"},	
};


/* Send one command to the codec */
int hda_send_cmd( HDAAudioDriver_s* psDriver, int nCodec, int nNode, int nDirect,
				int nVerb, int nPara )
{
	/* Build command */
	uint32 nVal;
	uint32 nWp;
	
	
	if( psDriver->failed )
		return -EIO;
	nVal = ( (uint32)nCodec & 0x0f ) << 28;
	nVal |= nDirect << 27;
	nVal |= nNode << 20;
	nVal |= nVerb << 8;
	nVal |= nPara;
	
	/* Add command */
	LOCK( psDriver->hLock );
	
	
	nWp = readb( psDriver->nBaseAddr + HDA_REG_CORBWP );
	nWp++;
	nWp %= psDriver->sCorb.entries;
	
	//printk( "Write pointer %x\n", nWp );
	spinlock_saveflags( &psDriver->commandLock );
	psDriver->sRirb.nCmds++;
#ifdef HDA_TIMINGS
	psDriver->codecTiming.sent = get_system_time();
	++psDriver->codecTiming.commands;
#endif
#ifdef HDA_COMMAND_TEST
	if( psDriver->fault >= MISSING_REPLY )
	{
		/* Leave one outstanding command with no hardware response. */
		spinunlock_restoreflags( &psDriver->commandLock );
		UNLOCK( psDriver->hLock );
		return 0;
	}
#endif
	psDriver->sCorb.pBuf[nWp] = nVal;
	__asm__ volatile( "" ::: "memory" );
	writew( nWp, psDriver->nBaseAddr + HDA_REG_CORBWP );
	spinunlock_restoreflags( &psDriver->commandLock );
	
	UNLOCK( psDriver->hLock );
	
	return( 0 );
}

static void hda_update_rirb( HDAAudioDriver_s* psDriver )
{
	uint32 nWp = readb( psDriver->nBaseAddr + HDA_REG_RIRBWP );
	uint32 nRp;
	uint32 nVal;
	uint32 nValEx;
	//printk( "RIRB pointer %x\n", nWp );
	if( nWp >= psDriver->sRirb.entries || nWp == psDriver->sRirb.nWp )
		return;
	psDriver->sRirb.nWp = nWp;
	__asm__ volatile( "" ::: "memory" );
	
	while( psDriver->sRirb.nRp != nWp )
	{
		psDriver->sRirb.nRp++;
		psDriver->sRirb.nRp %= psDriver->sRirb.entries;
		nRp = psDriver->sRirb.nRp << 1;
		nValEx = psDriver->sRirb.pBuf[nRp + 1];
		nVal = psDriver->sRirb.pBuf[nRp];
		
		if( nValEx & HDA_RIRB_EX_UNSOL_EV ) {
			printk( "Got Unsol event!\n" );
		}
		else if( psDriver->sRirb.nCmds && ( nValEx & 15 ) == psDriver->info.codec )
		{
			psDriver->sRirb.nCmds--;
#ifdef HDA_TIMINGS
			int64 elapsed = get_system_time() - psDriver->codecTiming.sent;
			if( elapsed > psDriver->codecTiming.longest )
				psDriver->codecTiming.longest = elapsed;
			++psDriver->codecTiming.replies;
#endif
			psDriver->sRirb.nResult = nVal;
			//printk( "Result %x\n", nVal );
		}
		
	}
}

/* One command at a time under hLock. A timeout describes the wait,
 * not the controller. Check both the IRQ result and the response ring
 * before abandoning this command. Never trust an overrun. */
int hda_get_response( HDAAudioDriver_s *d, uint32 *value )
{
	uint32 flags = spinlock_disable( &d->commandLock );
	int rc = 0;
	bool pending = d->sRirb.nCmds != 0;
#ifdef HDA_COMMAND_TEST
	if( d->fault == MISSED_WAKE )
		pending = true;
	int fault = d->fault, left = 0;
#endif
	if( !d->failed && pending )
	{
		rc = spinunlock_and_suspend_ex( d->response, &d->commandLock, flags, SEM_NOSIG, 50000 );
		flags = spinlock_disable( &d->commandLock );
		if( rc == -ETIME )
		{
#ifdef HDA_TIMINGS
			++d->codecTiming.expired;
#endif
#ifdef HDA_COMMAND_TEST
			left = d->sRirb.nCmds;
			if( d->fault != STUCK_CODEC )
				d->fault = NO_FAULT;
#endif
			uint8 status = readb( d->nBaseAddr + HDA_REG_RIRBSTS ) & RIRB_INT_MASK;
			if( status )
				writeb( status, d->nBaseAddr + HDA_REG_RIRBSTS );
			if( status & RIRB_INT_OVERRUN )
				d->failed = true;
			if( !d->failed && d->sRirb.nCmds )
				hda_update_rirb( d );
			if( !d->sRirb.nCmds )
				rc = 0;
		}
	}
	if( d->failed || ( rc >= 0 && d->sRirb.nCmds ) )
		rc = -EIO;
	if( rc < 0 )
		d->failed = true;
	else if( value )
		*value = d->sRirb.nResult;
	spinunlock_enable( &d->commandLock, flags );
#ifdef HDA_COMMAND_TEST
	if( fault )
	{
		printk( "HDA test fault=%d pending=%d result=%d\n", fault, left, rc );
		return rc;
	}
#endif
	if( rc == -ETIME )
		printk( "HDA: Timeout waiting for response!\n" );
	return rc;
}

/* Streams */

static int hda_check_format( HDAAudioDriver_s *d, const HDAFormat_s *f )
{
	uint32 bit = f->nSampleRate == 44100 ? HDA_44100 : f->nSampleRate == 48000 ? HDA_48000 : 0;
	return f->nChannels == 2 && f->nResolution == 16 && ( bit & d->info.rates ) ? 0 : -EINVAL;
}

static int program_format( HDAAudioDriver_s* psDriver, HDAStream_s* psStream, int nChannels, int nSampleRate )
{
	int nTimeout;
	uint8 nVal;
	uint32 nFormat = 0;
	int i;
#ifdef HDA_TIMINGS
	++psDriver->codecTiming.resets;
#endif
#ifdef HDA_COMMAND_TEST
	/* The first writer sets format, then issues two CLEARs. The next
	 * writer exercises a lost initial command. */
	spinlock_saveflags( &psDriver->commandLock );
	if( psDriver->testStep < 4 )
	{
		++psDriver->testStep;
		psDriver->fault = psDriver->testStep <= 2 ? psDriver->testStep : MISSING_REPLY;
	}
	else if( psDriver->testStep == 5 && psStream->periodFrames == 128 )
		psDriver->fault = STUCK_CODEC;
	spinunlock_restoreflags( &psDriver->commandLock );
#endif
	/* Stream format */
	if( nSampleRate == 44100 )
		nFormat = 0x4000;
	else if( nSampleRate == 48000 )
		nFormat = 0x0000;
	
	nFormat |= nChannels - 1;
	nFormat |= 0x10; // 16 bit
	
	/* Save data */
	psStream->nChannels = nChannels;
	psStream->nSampleRate = nSampleRate;
	
	/* Reset */
	writeb( readb( psStream->nIoBase + HDA_REG_SD_CTL ) &~ SD_CTL_DMA_START, psStream->nIoBase + HDA_REG_SD_CTL );
	writeb( readb( psStream->nIoBase + HDA_REG_SD_CTL ) | SD_CTL_STREAM_RESET, psStream->nIoBase + HDA_REG_SD_CTL );
	snooze( 3 );
	
	nTimeout = 300;
	while( !( ( nVal = readb( psStream->nIoBase + HDA_REG_SD_CTL ) ) & SD_CTL_STREAM_RESET ) && --nTimeout )
	;
	
	if( !nTimeout ) return -EIO;
	nVal &= ~SD_CTL_STREAM_RESET;
	writeb( nVal, psStream->nIoBase + HDA_REG_SD_CTL );
	
	nTimeout = 300;
	while( ( ( nVal = readb( psStream->nIoBase + HDA_REG_SD_CTL ) ) & SD_CTL_STREAM_RESET ) && --nTimeout )
	;
	
	if( !nTimeout ) return -EIO;

	/* Stream tag */
	writel( ( readl( psStream->nIoBase + HDA_REG_SD_CTL ) &~ SD_CTL_STREAM_TAG_MASK )
			| ( psStream->nStreamTag << SD_CTL_STREAM_TAG_SHIFT ), psStream->nIoBase + HDA_REG_SD_CTL );
	/* Buffer size */
	writel( psStream->nFragSize * psStream->nFragNumber, psStream->nIoBase + HDA_REG_SD_CBL );
	
	/* Buffer size */
	writew( nFormat, psStream->nIoBase + HDA_REG_SD_FORMAT );
	
	/* LVI */
	writew( psStream->nLVI, psStream->nIoBase + HDA_REG_SD_LVI );
	
	/* Load SGD table */
	writel( psStream->nSgdPhysAddr, psStream->nIoBase + HDA_REG_SD_BDLPL );
	writel( 0, psStream->nIoBase + HDA_REG_SD_BDLPU );
	
	/* hda_start enables stream interrupts with DMA. */
	writeb( SD_INT_MASK, psStream->nIoBase + HDA_REG_SD_STS );
	
	/* Enable codec */
	int rc = 0;
	for( i = 0; i < psDriver->nOutputPaths && !rc; i++ )
	{
		int dac = psDriver->pasOutputPaths[i].nDacNode;
		rc = hda_send_cmd( psDriver, psDriver->info.codec, dac, 0, AC_VERB_SET_CHANNEL_STREAMID,
		                   psStream->nStreamTag << 4 );
		if( !rc )
			rc = hda_get_response( psDriver, NULL );
		if( !rc )
			rc = hda_send_cmd( psDriver, psDriver->info.codec, dac, 0, AC_VERB_SET_STREAM_FORMAT, nFormat );
		if( !rc )
			rc = hda_get_response( psDriver, NULL );
	}
	return rc;
}

static void free_buffers( HDAStream_s *s )
{
	if( s->hBufArea >= 0 )
		delete_area( s->hBufArea );
	if( s->hSgdArea >= 0 )
		delete_area( s->hSgdArea );
	s->hBufArea = s->hSgdArea = -1;
}

static status_t hda_create_buffers( HDAAudioDriver_s* psDriver, HDAStream_s* psStream, int nChannels, int nSampleRate, int nResolution )
{
	/* Keep the hardware ring much larger than the queued window. */
	/* Descriptors must start on 128-byte boundaries and hold whole
	 * sample frames. Multiplying both alignments can exceed a page. */
	psStream->nFragSize = nChannels == 2 ? 4 * psStream->periodFrames : HDA_MAX_FRAG_SIZE;
	while( psStream->nFragSize % ( 2 * nChannels ) )
		psStream->nFragSize -= 128;
	if( !psStream->nFragSize )
		return -EINVAL;
	psStream->nFragNumber = HDA_MAX_FRAGS;

	uint8* pAddress = NULL;
	psStream->hSgdArea = create_area( "hda_dma", (void**)&pAddress, PAGE_SIZE, PAGE_SIZE, AREA_FULL_ACCESS | AREA_KERNEL, AREA_CONTIGUOUS );
	if( psStream->hSgdArea < 0 )
		return -ENOMEM;
	psStream->pasSgTable = (volatile struct hda_sgd_table*)pAddress;
	memset( pAddress, 0, sizeof( struct hda_sgd_table ) * psStream->nFragNumber );
	
	/* Calculate number of pages */
	psStream->nPageNumber = ( psStream->nFragSize * psStream->nFragNumber ) / PAGE_SIZE +
		( ( ( psStream->nFragSize * psStream->nFragNumber ) % PAGE_SIZE ) ? 1 : 0 );
		
	printk( "Need %i pages\n", (int)psStream->nPageNumber );
	
	/* Create audio buffer */
	psStream->pBuffer = NULL;
	psStream->hBufArea = create_area( "hda_buf", (void**)&psStream->pBuffer, PAGE_SIZE * psStream->nPageNumber, PAGE_SIZE * psStream->nPageNumber, AREA_FULL_ACCESS | AREA_KERNEL, AREA_CONTIGUOUS );
	if( psStream->hBufArea < 0 )
		return -ENOMEM;
	memset( psStream->pBuffer, 0,  PAGE_SIZE * psStream->nPageNumber );
	uint32 nPhysAddr;
	if( get_area_physical_address( psStream->hBufArea, &nPhysAddr ) < 0 )
		return -EIO;
	printk("Buf: Address 0x%x -> 0x%x\n", (uint)psStream->pBuffer, (uint)nPhysAddr );
		
	/* Fill sgd table */
	uint i;
	for( i = 0; i < psStream->nFragNumber; i++ )
	{
		psStream->pasSgTable[i].count = psStream->nFragSize;
		psStream->pasSgTable[i].flags = 0x01;
		psStream->pasSgTable[i].addr = nPhysAddr;
		psStream->pasSgTable[i].addr_high = 0;
		nPhysAddr += psStream->nFragSize;
	}
	
	/* Get SGD address */
	if( get_area_physical_address( psStream->hSgdArea, &psStream->nSgdPhysAddr ) < 0 )
		return -EIO;
	printk("SG: Address 0x%x -> 0x%x\n", (uint)pAddress, (uint)psStream->nSgdPhysAddr );
	
	psStream->nLVI = psStream->nFragNumber - 1;
	psStream->nCIV = 0;
	
	return 0;
}

status_t hda_start( void* pDriverData )
{
	HDAStream_s* psStream = pDriverData;
	HDAAudioDriver_s* psDriver = psStream->psDriver;
	if( !psStream->bIsActive && !psStream->interrupted )
	{
		psStream->bIsActive = true;
		writel( readl( psDriver->nBaseAddr + HDA_REG_INTCTL ) | psStream->nIRQMask,
			psDriver->nBaseAddr + HDA_REG_INTCTL );
		writeb( readb( psStream->nIoBase + HDA_REG_SD_CTL ) | SD_CTL_DMA_START | SD_INT_MASK,
			psStream->nIoBase + HDA_REG_SD_CTL );
		
	}
	return( 0 );
}

void hda_stop( void* pDriverData )
{
	HDAStream_s* psStream = pDriverData;
	HDAAudioDriver_s* psDriver = psStream->psDriver;
	if( psStream->bIsActive )
	{
		psStream->bIsActive = false;
		writeb( readb( psStream->nIoBase + HDA_REG_SD_CTL ) & ~( SD_CTL_DMA_START | SD_INT_MASK ),
			psStream->nIoBase + HDA_REG_SD_CTL );
		writel( readl( psDriver->nBaseAddr + HDA_REG_INTCTL ) & ~psStream->nIRQMask,
			psDriver->nBaseAddr + HDA_REG_INTCTL );
		for( int n = 0; n < 300; ++n )
			if( !( readb( psStream->nIoBase + HDA_REG_SD_CTL ) & SD_CTL_DMA_START ) )
				return;
		++psStream->errors;
		psStream->interrupted = true;
	}
}


status_t hda_open( void *pNode, uint32 nFlags, void **pCookie )
{
	HDAStream_s* psStream = pNode;
	
	
	/* Check what open mode is requested */
	if( nFlags & ( O_WRONLY | O_RDWR ) )
	{
		/* This means that the application wants to read/write from the device
		and not just use the ioctl commands for the mixer */
		LOCK( psStream->psDriver->hLock );
		if( psStream->psDriver->suspended || psStream->psDriver->failed )
		{
			UNLOCK( psStream->psDriver->hLock );
			return -EIO;
		}
		if( psStream->bIsLocked )
		{
			UNLOCK( psStream->psDriver->hLock );
			return( -EBUSY );
		}
		psStream->bIsLocked = true;
		psStream->interrupted = false;
		psStream->periodFrames = 512;
		psStream->hBufArea = -1;
		psStream->hSgdArea = -1;
		UNLOCK( psStream->psDriver->hLock );
		*pCookie = (void *)1;
	}
	else
		*pCookie = NULL;
	return 0;
}

/* Disable bus mastering before discarding memory if a controller
 * fails to acknowledge STOP. Never sleep inside the interrupt lock. */
static void disable_dma( HDAAudioDriver_s *d )
{
	PCI_Info_s *pci = &d->sPCI;
	g_psBus->write_pci_config( pci->nBus, pci->nDevice, pci->nFunction, PCI_COMMAND, 2,
	                           ( d->pciCommand | PCI_COMMAND_MEMORY ) & ~PCI_COMMAND_MASTER );
	d->failed = true;
}

status_t hda_close( void *pNode, void *pCookie )
{
	HDAStream_s* psStream = pNode;
	
	if( (int)pCookie == 1 )
	{
		LOCK( psStream->psDriver->hLock );
		hda_clear( psStream );

		if( !psStream->psDriver->suspended && ( readb( psStream->nIoBase + HDA_REG_SD_CTL ) & SD_CTL_DMA_START ) )
			disable_dma( psStream->psDriver );
		free_buffers( psStream );
#ifdef HDA_TIMINGS
		HDAAudioDriver_s *d = psStream->psDriver;
		spinlock_saveflags( &d->commandLock );
		typeof( d->codecTiming ) timing = d->codecTiming;
		spinunlock_restoreflags( &d->commandLock );
		printk( "HDA codec commands=%u irq=%u replies=%u max_us=%Ld resets=%u expired=%u\n",
		        timing.commands, timing.interrupts, timing.replies, timing.longest, timing.resets, timing.expired );
#endif
		psStream->bIsLocked = false;
		UNLOCK( psStream->psDriver->hLock );
	}
	return 0;
}

int hda_write( void *node, void *cookie, off_t offset, const void *data, size_t size )
{
	HDAStream_s *s = node;
	if( (int)cookie != 1 )
		return -EINVAL;
	LOCK( s->psDriver->hLock );
	int rc = s->interrupted || s->psDriver->suspended || s->psDriver->failed ? -EIO :
		s->hBufArea < 0 ? -EINVAL : hda_pcm_write( s, data, size );
	UNLOCK( s->psDriver->hLock );
	return rc;
}

static status_t hda_control( void *pNode, void *pCookie, uint32 nCommand, void *pArgs, bool bFromKernel )
{
	HDAStream_s* psStream = pNode;
	HDAAudioDriver_s* psDriver = psStream->psDriver;
	switch( nCommand )
	{
		case IOCTL_GET_USERSPACE_DRIVER:
			memcpy_to_user( pArgs, "hd_audio.so", strlen( "hd_audio.so" ) );
		break;
		
		case HDA_GET_CARD_INFO:
		{
			HDACardInfo_s sInfo;
			memset( &sInfo, 0, sizeof( sInfo ) );
			sInfo.nDeviceID = psDriver->nDeviceID;
			sInfo.nDeviceHandle = psDriver->sPCI.nHandle;
			strcpy( sInfo.zName, psStream->zName );
			sInfo.bRecord = psStream->bIsRecord;
			sInfo.bSPDIF = false;
			sInfo.nMaxChannels = 2;
			sInfo.nFormats = psDriver->info.rates | AC_SUPPCM_BITS_16;
			sInfo.nMaxSampleRate = psDriver->info.rates & HDA_48000 ? 48000 : 44100;
			sInfo.nMaxResolution = 16;
			memcpy_to_user( pArgs, &sInfo, sizeof( sInfo ) );
		}
		break;
		case HDA_SET_PERIOD:
		{
			uint32 frames;
			if( psStream->hBufArea >= 0 )
				return -EBUSY;
			if( memcpy_from_user( &frames, pArgs, sizeof( frames ) ) < 0 )
				return -EFAULT;
			if( frames != 128 && frames != 256 && frames != 512 )
				return -EINVAL;
			psStream->periodFrames = frames;
			return 0;
		}
		case HDA_SET_FORMAT:
		{
			HDAFormat_s sFormat;
			int nError;
			if( psStream->hBufArea >= 0 )
				return -EBUSY;
			if( memcpy_from_user( &sFormat, pArgs, sizeof( sFormat ) ) < 0 )
				return -EFAULT;
			
			nError = hda_check_format( psDriver, &sFormat );
			if( nError < 0 )
				return( nError );
			nError = hda_create_buffers( psStream->psDriver, psStream, sFormat.nChannels, sFormat.nSampleRate, sFormat.nResolution );
			if( nError >= 0 )
				nError = hda_reset_pcm( psStream, sFormat.nChannels, sFormat.nSampleRate, true );
			if( nError < 0 )
				free_buffers( psStream );
			return nError;
		}
		break;
		case HDA_GET_BUFFER_SIZE:
		{
			//printk("GetBufferSize!\n");
			uint32 nBufferSize = psStream->nFragSize * psStream->nFragNumber;
			memcpy_to_user( pArgs, &nBufferSize, sizeof( uint32 ) );
		}
		break;
		case HDA_POSITION:
		case HDA_GET_DELAY:
		{
			HDAPosition_s pos = hda_position( psStream );
#ifdef HDA_COMMAND_TEST
			if( psDriver->testStep == 4 && pos.running && pos.played >= psStream->nSampleRate )
			{
				/* Let the queue run dry. The next write must reprogram
				 * the stopped stream through the real underrun path. */
				++psDriver->testStep;
				spinlock_saveflags( &psDriver->commandLock );
				psDriver->fault = MISSING_REPLY;
				spinunlock_restoreflags( &psDriver->commandLock );
				snooze( 120000 );
			}
#endif
			if( nCommand == HDA_POSITION )
				return memcpy_to_user( pArgs, &pos, sizeof( pos ) );
			uint32 delay = pos.queued * 2 * psStream->nChannels;
			return memcpy_to_user( pArgs, &delay, sizeof( delay ) );
		}
		case HDA_CLEAR:
			hda_clear( psStream );
			return hda_reset_pcm( psStream, psStream->nChannels, psStream->nSampleRate, false );
		case HDA_PAUSE:
		case HDA_RESUME:
			spinlock_saveflags( &psStream->lock );
			psStream->paused = nCommand == HDA_PAUSE;
#ifdef HDA_TIMINGS
			psStream->timing.last = 0;
#endif
			if( psStream->paused )
				hda_stop( psStream );
			else if( psStream->queued )
				hda_start( psStream );
			hda_signal_refill( psStream );
			spinunlock_restoreflags( &psStream->lock );
			return 0;
		case HDA_DRAIN:
			return hda_drain( psStream );
		case HDA_GET_OUTPUT_INFO:
			return memcpy_to_user( pArgs, &psDriver->info, sizeof( psDriver->info ) );
		default:
			return -ENOTTY;
	}
	return 0;
}

#ifdef HDA_RESUME_TEST
/* Disposable guest only. Fire once per case on the writer's thread.
 * Reserve the event under the existing locks, then drop both before PM. */
static bool test_interruption( HDAStream_s *s )
{
	HDAAudioDriver_s *d = s->psDriver;
	spinlock_saveflags( &s->lock );
	bool paused = s->paused && s->queued && !d->testedPause;
	bool playing = s->bIsActive && s->completed >= s->nSampleRate && !d->testedPlayback;
	d->testedPause |= paused;
	d->testedPlayback |= playing;
	spinunlock_restoreflags( &s->lock );
	return paused || playing;
}
#endif

status_t hda_ioctl( void *node, void *cookie, uint32 cmd, void *args, bool kernel )
{
	HDAStream_s *s = node;
	bool pcm = ( cmd >= HDA_SET_FORMAT && cmd <= HDA_CLEAR ) || ( cmd >= HDA_POSITION && cmd <= HDA_SET_PERIOD );
	if( pcm && (int)cookie != 1 )
		return -EINVAL;
	LOCK( s->psDriver->hLock );
	int rc = s->psDriver->suspended || s->psDriver->failed || ( pcm && s->interrupted ) ? -EIO :
		pcm && cmd != HDA_SET_FORMAT && cmd != HDA_SET_PERIOD && s->hBufArea < 0 ? -EINVAL :
		hda_control( node, cookie, cmd, args, kernel );
#ifdef HDA_RESUME_TEST
	bool interrupt = !rc && cmd == HDA_POSITION && test_interruption( s );
#endif
	UNLOCK( s->psDriver->hLock );
#ifdef HDA_RESUME_TEST
	if( interrupt )
	{
		int status = device_suspend( 0, 0, s->psDriver );
		if( !status )
			status = device_resume( 0, 0, s->psDriver );
		printk( "HDA resume test status=%d\n", status );
		return -EIO;
	}
#endif
	return rc;
}

/* The mixer replenishes at two descriptors. Registration and interrupt
 * retirement share the stream lock. Detach waiters before signalling
 * them, including when a reset or suspend ends the wait. */
void hda_signal_refill( HDAStream_s *s )
{
	if( !s->writers )
		return;
	if( !s->interrupted && !s->errors &&
	    ( s->paused || ( s->bIsActive && s->queued > 2*s->nFragSize ) ) )
		return;
	while( s->writers )
	{
		SelectRequest_s *r = s->writers;
		s->writers = r->sr_psNext;
		r->sr_bReady = true;
		unlock_semaphore( r->sr_hSema );
	}
}

static int hda_add_select( void *node, void *cookie, SelectRequest_s *r )
{
	HDAStream_s *s = node;
	if( cookie && r->sr_nMode == SELECT_WRITE )
	{
		spinlock_saveflags( &s->lock );
		r->sr_psNext = s->writers;
		s->writers = r;
		hda_signal_refill( s );
		spinunlock_restoreflags( &s->lock );
	}
	return 0;
}

static int hda_rem_select( void *node, void *cookie, SelectRequest_s *r )
{
	HDAStream_s *s = node;
	if( cookie && r->sr_nMode == SELECT_WRITE )
	{
		spinlock_saveflags( &s->lock );
		SelectRequest_s **link = &s->writers;
		while( *link && *link != r )
			link = &( *link )->sr_psNext;
		if( *link )
			*link = r->sr_psNext;
		spinunlock_restoreflags( &s->lock );
	}
	return 0;
}

DeviceOperations_s g_sOperations = {
	hda_open,
	hda_close,
	hda_ioctl,
	NULL,
	hda_write,
	.add_select_req = hda_add_select,
	.rem_select_req = hda_rem_select
};



static int hda_init_stream( HDAAudioDriver_s* psDriver, int nChannel, char* pzName, int nReg, uint32 nIRQMask, bool bSPDIF, bool bRecord )
{
	/* Initialize stream structure */
	psDriver->sStream[nChannel].psDriver = psDriver;
	psDriver->sStream[nChannel].nStreamTag = nChannel + 1;
	psDriver->sStream[nChannel].nBaseAddr = psDriver->nBaseAddr;
	psDriver->sStream[nChannel].nIoBase = psDriver->nBaseAddr + nReg;
	psDriver->sStream[nChannel].hSgdArea = -1;
	psDriver->sStream[nChannel].nIRQMask = nIRQMask;
	//psDriver->sStream[nChannel].bIsSPDIF = bSPDIF;
	psDriver->sStream[nChannel].bIsRecord = bRecord;
	psDriver->sStream[nChannel].nChannels = 2;
	psDriver->sStream[nChannel].nSampleRate = 48000;
	sprintf( psDriver->sStream[nChannel].zName, "%s %s", psDriver->zName, pzName );
	
	spinlock_init( &psDriver->sStream[nChannel].lock, "hda_pcm" );

	/* Create node */
	char zNodePath[PATH_MAX];
	sprintf( zNodePath, "audio/hda_%i_%s", psDriver->sPCI.nHandle, pzName );

	if( create_device_node( psDriver->nDeviceID,  psDriver->sPCI.nHandle, zNodePath, &g_sOperations, &psDriver->sStream[nChannel] ) < 0 )
	{
		printk( "Error: Failed to create device node %s\n", zNodePath );
		return -EIO;
	}
	
	psDriver->nNumStreams++;
	
	printk( "Add stream %s @ 0x%x %x\n", pzName, (uint)psDriver->sStream[nChannel].nIoBase, nIRQMask );
	return 0;
}

/* Interrupts */
int hda_interrupt( int irq, void *dev_id, SysCallRegs_s *regs )
{
	HDAAudioDriver_s* psDriver = dev_id;
	
	uint32 nStatus = readl( psDriver->nBaseAddr + HDA_REG_INTSTS );
	if( !nStatus || nStatus == 0xffffffff )
		return( 0 );
		
	//printk( "Got IRQ!\n" );
	
	/* Check streams */
	int i = 0;
	for( i = 0; i < psDriver->nNumStreams; i++ )
	{
		HDAStream_s* psStream = &psDriver->sStream[i];
		if( !( nStatus & ( psStream->nIRQMask ) ) )
			continue;
		hda_pcm_interrupt( psStream );
	}

	/* Check RIRB status */
	if( nStatus & HDA_INT_CTRL_EN )
	{
		spinlock_saveflags( &psDriver->commandLock );
		nStatus = readb( psDriver->nBaseAddr + HDA_REG_RIRBSTS ) & RIRB_INT_MASK;
		if( !nStatus )
		{
			spinunlock_restoreflags( &psDriver->commandLock );
			return 0;
		}
		writeb( nStatus, psDriver->nBaseAddr + HDA_REG_RIRBSTS );
#ifdef HDA_TIMINGS
		++psDriver->codecTiming.interrupts;
#endif
#ifdef HDA_COMMAND_TEST
		if( psDriver->fault == UNREAD_REPLY )
		{
			spinunlock_restoreflags( &psDriver->commandLock );
			return 0;
		}
#endif
		if( nStatus & RIRB_INT_OVERRUN )
			psDriver->failed = true;
		else
			hda_update_rirb( psDriver );
		bool notify = psDriver->failed || !psDriver->sRirb.nCmds;
#ifdef HDA_COMMAND_TEST
		if( psDriver->fault == MISSED_WAKE )
			notify = false;
#endif
		if( notify )
			wakeup_sem( psDriver->response, false );
		spinunlock_restoreflags( &psDriver->commandLock );
	}
	return 0;
}

static status_t hda_reset( HDAAudioDriver_s* psDriver )
{
	uint32 base = psDriver->nBaseAddr;
	for( int state = 0; state <= 1; ++state )
	{
		writel( state, base + HDA_REG_GCTL );
		int count = 50;
		while( ( readl( base + HDA_REG_GCTL ) & HDA_GCTL_RESET ) != state )
		{
			if( !--count )
				return -EIO;
			snooze( 1000 );
		}
		snooze( 1000 );
	}
	psDriver->nCodecMask = readw( base + HDA_REG_STATESTS ) & 0x7fff;
	return psDriver->nCodecMask ? 0 : -ENODEV;
}

static void hda_init_irq( HDAAudioDriver_s* psDriver )
{
	/* Clear interrupts */
	writew( psDriver->nCodecMask, psDriver->nBaseAddr + HDA_REG_STATESTS );
	writeb( RIRB_INT_MASK, psDriver->nBaseAddr + HDA_REG_RIRBSTS );
	writel( HDA_INT_CTRL_EN | HDA_INT_ALL_STREAM, psDriver->nBaseAddr + HDA_REG_INTSTS );
	
	/* Enable interrupts */
	writel( readl( psDriver->nBaseAddr + HDA_REG_INTCTL )
		| HDA_INT_CTRL_EN | HDA_INT_GLOBAL_EN, psDriver->nBaseAddr + HDA_REG_INTCTL );
	
}

static uint32 ring_size( uint32 reg )
{
	uint8 caps = readb( reg );
	int code = caps & 0x40 ? 2 : caps & 0x20 ? 1 : 0;
	writeb( code, reg );
	int actual = readb( reg ) & 3;
	return actual == 2 ? 256 : actual == 1 ? 16 : actual == 0 ? 2 : 0;
}

static int hda_init_cmd_buf( HDAAudioDriver_s* psDriver )
{
	uint32 nPhysical;
	if( get_area_physical_address( psDriver->hCmdBufArea, &nPhysical ) < 0 )
		return -EIO;
	
	printk( "CORB @ 0x%x mapped to 0x%x\n", (uint32)psDriver->pCmdBufAddr, nPhysical );
	
	/* Initialize corb */
	psDriver->sCorb.pBuf = psDriver->pCmdBufAddr;
	writel( nPhysical, psDriver->nBaseAddr + HDA_REG_CORBLBASE );	
	writel( 0, psDriver->nBaseAddr + HDA_REG_CORBUBASE );
	
	psDriver->sCorb.entries = ring_size( psDriver->nBaseAddr + HDA_REG_CORBSIZE );
	writew( 0, psDriver->nBaseAddr + HDA_REG_CORBWP );	
	writew( HDA_RBRWP_CLR, psDriver->nBaseAddr + HDA_REG_CORBRP );
	readw( psDriver->nBaseAddr + HDA_REG_CORBRP );
	writew( 0, psDriver->nBaseAddr + HDA_REG_CORBRP );
	if( readw( psDriver->nBaseAddr + HDA_REG_CORBRP ) & HDA_RBRWP_CLR )
		return -EIO;
	writeb( HDA_RBCTL_DMA_EN, psDriver->nBaseAddr + HDA_REG_CORBCTL );
	
	/* Initialize rirb */
	nPhysical += PAGE_SIZE / 2;
	psDriver->sRirb.pBuf = psDriver->pCmdBufAddr + PAGE_SIZE / 2 / 4;
	
	
	printk( "RIRB @ 0x%x mapped to 0x%x\n", (uint32)psDriver->sRirb.pBuf, nPhysical );
	
	writel( nPhysical, psDriver->nBaseAddr + HDA_REG_RIRBLBASE );	
	writel( 0, psDriver->nBaseAddr + HDA_REG_RIRBUBASE );
	
	psDriver->sRirb.entries = ring_size( psDriver->nBaseAddr + HDA_REG_RIRBSIZE );
	writew( HDA_RBRWP_CLR, psDriver->nBaseAddr + HDA_REG_RIRBWP );	
	writew( 1, psDriver->nBaseAddr + HDA_REG_RINTCNT );	
	writeb( HDA_RBCTL_DMA_EN | HDA_RBCTL_IRQ_EN | RIRB_INT_OVERRUN, psDriver->nBaseAddr + HDA_REG_RIRBCTL );
	return psDriver->sCorb.entries && psDriver->sRirb.entries ? 0 : -EIO;
}

static int quiesce( HDAAudioDriver_s *d )
{
	writel( 0, d->nBaseAddr + HDA_REG_INTCTL );
	writeb( 0, d->nBaseAddr + HDA_REG_CORBCTL );
	writeb( 0, d->nBaseAddr + HDA_REG_RIRBCTL );
	for( int i = 0; i < 50; ++i )
	{
		if( !( ( readb( d->nBaseAddr + HDA_REG_RIRBCTL ) |
		        readb( d->nBaseAddr + HDA_REG_CORBCTL ) ) & HDA_RBCTL_DMA_EN ) )
			return 0;
		snooze( 100 );
	}
	disable_dma( d );
	return -EIO;
}

static int discover( HDAAudioDriver_s *d )
{
	if( quiesce( d ) < 0 || hda_reset( d ) < 0 )
		return -EIO;
	spinlock_saveflags( &d->commandLock );
	d->failed = false;
	memset( &d->sRirb, 0, sizeof( d->sRirb ) );
	spinunlock_restoreflags( &d->commandLock );
	d->info.codec_mask = d->nCodecMask;
	writel( 0, d->nBaseAddr + HDA_REG_DPLBASE );
	writel( 0, d->nBaseAddr + HDA_REG_DPUBASE );
	if( hda_init_cmd_buf( d ) < 0 )
		return -EIO;
	hda_init_irq( d );
	for( int i = 0; i < 15 && !d->failed; ++i )
	{
		if( !( d->nCodecMask & ( 1u << i ) ) )
			continue;
		d->info.codec = i;
		if( !hda_initialize_codec( d, i ) )
		{
			printk( "HDA: stream %u, codec %i (%x), routes %x rates %x\n",
			        d->info.stream, i, d->info.codec_id, d->info.routes, d->info.rates );
			return 0;
		}
	}
	return -ENODEV;
}

/* Called with hLock held and the PCM stream stopped. Only re-probe
 * for a genuinely missing format response. Discovery and the one
 * startup retry cannot recurse into recovery. */
int hda_set_format( HDAStream_s *s, int channels, int rate, bool initial )
{
	HDAAudioDriver_s *d = s->psDriver;
	int rc = program_format( d, s, channels, rate );
	if( rc != -ETIME )
		return rc;

	HDAOutputInfo_s previous = d->info;
	spinlock_saveflags( &s->lock );
	bool stopped = !s->bIsActive && !s->interrupted && !s->errors;
	spinunlock_restoreflags( &s->lock );
	if( !stopped || d->suspended || ( readb( s->nIoBase + HDA_REG_SD_CTL ) & SD_CTL_DMA_START ) )
		return -EIO;

	rc = discover( d );
	if( !rc && ( d->info.codec != previous.codec || d->info.codec_id != previous.codec_id ||
	             d->info.routes != previous.routes || d->info.rates != previous.rates ) )
		rc = -ENODEV;
	if( !rc && initial )
		rc = program_format( d, s, channels, rate );
	if( rc < 0 )
	{
		quiesce( d );
		d->failed = true;
		printk( "HDA: codec recovery failed (%d)\n", rc );
		return -EIO;
	}

	/* An established stream has lost its position. Reject this writer
	 * and let the mixer and player reopen from the last observed clock. */
	if( !initial )
	{
		spinlock_saveflags( &s->lock );
		s->interrupted = true;
		hda_signal_refill( s );
		wakeup_sem( s->wake, true );
		spinunlock_restoreflags( &s->lock );
	}
	printk( "HDA: codec recovered initial=%d\n", initial );
	return initial ? 0 : -EIO;
}

static status_t hda_init( int nDeviceID, PCI_Info_s sPCI, char* zName, bool known )
{
	uint32 bar = sPCI.u.h0.nBase0;
	if( !( bar & PAGE_MASK ) || ( bar & 0xffb ) || ( ( bar & 4 ) && sPCI.u.h0.nBase1 ) ||
	    !sPCI.u.h0.nInterruptLine || sPCI.u.h0.nInterruptLine == 255 )
		return -ENODEV;
	HDAAudioDriver_s* psDriver;
	void* pAddr = NULL;
	
	psDriver = kmalloc( sizeof( HDAAudioDriver_s ), MEMF_KERNEL | MEMF_CLEAR );
	if( psDriver == NULL )
	{
		printk( "Out of memory\n" );
		return( -ENOMEM );
	}
	
	if( claim_device( nDeviceID, sPCI.nHandle, zName, DEVICE_AUDIO ) != 0 )
	{
		kfree( psDriver );
		return -EBUSY;
	}
	/* Both command rings and the PCM stream use bus-master DMA. */
	uint16 nEnable = PCI_COMMAND_MASTER | PCI_COMMAND_MEMORY;
	uint16 nCommand = g_psBus->read_pci_config( sPCI.nBus, sPCI.nDevice, sPCI.nFunction, PCI_COMMAND, 2 );
	psDriver->pciCommand = nCommand;
	g_psBus->write_pci_config( sPCI.nBus, sPCI.nDevice, sPCI.nFunction, PCI_COMMAND, 2, nCommand | nEnable );
	nCommand = g_psBus->read_pci_config( sPCI.nBus, sPCI.nDevice, sPCI.nFunction, PCI_COMMAND, 2 );
	if( nCommand == 0xffff || ( nCommand & nEnable ) != nEnable )
	{
		goto restore;
	}

	psDriver->nDeviceID = nDeviceID;
	psDriver->sPCI = sPCI;
	strcpy( psDriver->zName, zName );
	
	printk( "VendorID: 0x%x DeviceID: 0x%x\n", (uint)sPCI.nVendorID, (uint)sPCI.nDeviceID );
	
	/* Create structure */
	printk( "MMIO IO @ 0x%x\n", sPCI.u.h0.nBase0 & PCI_ADDRESS_MEMORY_32_MASK );
		
	/* Remap registers. Be careful with page alignment */
	psDriver->hBaseArea = create_area( "hda_mmio", &pAddr, PAGE_SIZE, PAGE_SIZE, AREA_KERNEL | AREA_ANY_ADDRESS, AREA_NO_LOCK );
	if( psDriver->hBaseArea < 0 || remap_area( psDriver->hBaseArea, (void*)( ( sPCI.u.h0.nBase0 & PCI_ADDRESS_MEMORY_32_MASK ) & PAGE_MASK ) ) < 0 )
	{
		if( psDriver->hBaseArea >= 0 ) delete_area( psDriver->hBaseArea );
		goto restore;
	}
	psDriver->nBaseAddr = (uint32)pAddr + ( ( sPCI.u.h0.nBase0 & PCI_ADDRESS_MEMORY_32_MASK ) - ( ( sPCI.u.h0.nBase0 & PCI_ADDRESS_MEMORY_32_MASK ) & PAGE_MASK ) );
	
	if( known )
	{
		uint8 nVal = g_psBus->read_pci_config( psDriver->sPCI.nBus, psDriver->sPCI.nDevice, psDriver->sPCI.nFunction, HDA_PCIREG_TCSEL, 1 );
		nVal &= 0xf8;
		g_psBus->write_pci_config( psDriver->sPCI.nBus, psDriver->sPCI.nDevice, psDriver->sPCI.nFunction, HDA_PCIREG_TCSEL, 1, nVal );
		
		/* For ATI SB450 azalia HD audio, we need to enable snoop */
		if( sPCI.nVendorID == 0x1002 && ( sPCI.nDeviceID != 0x793b && sPCI.nDeviceID != 0x7919 ) )
		{
			uint8 nVal = g_psBus->read_pci_config( psDriver->sPCI.nBus, psDriver->sPCI.nDevice, psDriver->sPCI.nFunction, ATI_SB450_HDAUDIO_MISC_CNTR2_ADDR, 1 );
			nVal &= 0xf8;
			nVal |= ATI_SB450_HDAUDIO_ENABLE_SNOOP;
			g_psBus->write_pci_config( psDriver->sPCI.nBus, psDriver->sPCI.nDevice, psDriver->sPCI.nFunction, ATI_SB450_HDAUDIO_MISC_CNTR2_ADDR, 1, nVal );
		}
		/* For NVIDIA HDA, enable snoop */
		if( sPCI.nVendorID == 0x10de )
		{
			uint8 nVal = g_psBus->read_pci_config( psDriver->sPCI.nBus, psDriver->sPCI.nDevice, psDriver->sPCI.nFunction,NVIDIA_HDA_TRANSREG_ADDR, 1 );
			nVal &= 0xf0;
			nVal |= NVIDIA_HDA_ENABLE_COHBITS;
			g_psBus->write_pci_config( psDriver->sPCI.nBus, psDriver->sPCI.nDevice, psDriver->sPCI.nFunction, NVIDIA_HDA_TRANSREG_ADDR, 1, nVal );
		}
	}
	
	uint16 caps = readw( psDriver->nBaseAddr + HDA_REG_GCAP );
	if( !( caps >> 12 ) || caps == 0xffff )
		goto unmap;
	uint32 stream = ( caps >> 8 ) & 15;
	psDriver->info.stream = stream;
	psDriver->info.device = sPCI.nHandle;
	strncpy( psDriver->info.name, zName, sizeof( psDriver->info.name ) - 1 );
	writel( 0, psDriver->nBaseAddr + HDA_REG_INTCTL );
	spinlock_init( &psDriver->commandLock, "hda_commands" );
	psDriver->response = create_semaphore( "hda_response", 0, 0 );
	psDriver->hLock = create_semaphore( "hda_lock", 1, SEM_RECURSIVE );
	psDriver->hCmdBufArea = create_area( "hda_cmd_buf", (void**)&psDriver->pCmdBufAddr, PAGE_SIZE, PAGE_SIZE, AREA_KERNEL | AREA_FULL_ACCESS, AREA_CONTIGUOUS );
	psDriver->sStream[0].wake = create_semaphore( "hda_pcm", 0, 0 );
	if( psDriver->hLock < 0 || psDriver->response < 0 || psDriver->sStream[0].wake < 0 || psDriver->hCmdBufArea < 0 )
		goto fail;
	psDriver->nIRQHandle = request_irq( sPCI.u.h0.nInterruptLine, hda_interrupt, NULL, SA_SHIRQ, "hda_audio", psDriver );
	if( psDriver->nIRQHandle < 0 )
		goto fail;
	if( discover( psDriver ) < 0 ||
	    hda_init_stream( psDriver, 0, "pcm", 0x80 + stream * 32, 1u << stream, false, false ) < 0 )
	{
		if( quiesce( psDriver ) < 0 )
			psDriver->pciCommand &= ~PCI_COMMAND_MASTER;
		release_irq( sPCI.u.h0.nInterruptLine, psDriver->nIRQHandle );
		goto fail;
	}
	set_device_data( sPCI.nHandle, psDriver );
	return 0;

fail:
	if( psDriver->sStream[0].wake >= 0 ) delete_semaphore( psDriver->sStream[0].wake );
	if( psDriver->hLock >= 0 ) delete_semaphore( psDriver->hLock );
	if( psDriver->response >= 0 ) delete_semaphore( psDriver->response );
	if( psDriver->hCmdBufArea >= 0 ) delete_area( psDriver->hCmdBufArea );
unmap:
	delete_area( psDriver->hBaseArea );
restore:
	g_psBus->write_pci_config( sPCI.nBus, sPCI.nDevice, sPCI.nFunction, PCI_COMMAND, 2, psDriver->pciCommand );
	release_device( sPCI.nHandle );
	kfree( psDriver );
	return -EIO;
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

status_t device_init( int nDeviceID )
{
	
	int nNumDevices = sizeof( g_sDevices ) / sizeof( struct audio_device );
	int nDeviceNum;
	PCI_Info_s sInfo;
	int nPCINum;

	bool bDevFound = false;

	/* Get PCI busmanager */
	g_psBus = get_busmanager( PCI_BUS_NAME, PCI_BUS_VERSION );
	if ( g_psBus == NULL )
		return ( -ENODEV );

	/* Look for the device */
	for ( nPCINum = 0; g_psBus->get_pci_info( &sInfo, nPCINum ) == 0; ++nPCINum )
	{
		for ( nDeviceNum = 0; nDeviceNum < nNumDevices; ++nDeviceNum )
		{
			/* Compare vendor and device id */
			if ( sInfo.nVendorID == g_sDevices[nDeviceNum].nVendorID && sInfo.nDeviceID == g_sDevices[nDeviceNum].nDeviceID )
			{
				char zTemp[255];
				sprintf( zTemp, "%s %s", g_sDevices[nDeviceNum].zVendorName, g_sDevices[nDeviceNum].zDeviceName );
				/* Init card */
				if( hda_init( nDeviceID, sInfo, zTemp, true ) == 0 )
					bDevFound = true;
				break;
			}
		}
		if( nDeviceNum == nNumDevices && sInfo.nClassBase == 4 && sInfo.nClassSub == 3 && !sInfo.nClassApi )
		{
			char name[64];
			sprintf( name, "HD Audio %04x:%04x", sInfo.nVendorID, sInfo.nDeviceID );
			if( !hda_init( nDeviceID, sInfo, name, false ) )
				bDevFound = true;
		}
	}

	if ( !bDevFound )
	{
		disable_device( nDeviceID );
		return ( -ENODEV );
	}

	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

status_t device_suspend( int id, int handle, void *data )
{
	HDAAudioDriver_s *d = data;
	HDAStream_s *s = &d->sStream[0];
	/* Wake the writer before waiting for its mutex. The old descriptor
	 * must be reopened after resume, even when the codec is unchanged. */
	spinlock_saveflags( &s->lock );
	s->interrupted = true;
	hda_stop( s );
	hda_signal_refill( s );
	wakeup_sem( s->wake, true );
	spinunlock_restoreflags( &s->lock );
	LOCK( d->hLock );
	d->suspended = true;
	s->interrupted = true;
	hda_clear( s );
	if( quiesce( d ) < 0 || ( readb( s->nIoBase + HDA_REG_SD_CTL ) & SD_CTL_DMA_START ) )
	{
		disable_dma( d );
		d->pciCommand &= ~PCI_COMMAND_MASTER;
	}
	UNLOCK( d->hLock );
	return 0;
}

status_t device_resume( int id, int handle, void *data )
{
	HDAAudioDriver_s *d = data;
	LOCK( d->hLock );
	PCI_Info_s *pci = &d->sPCI;
	g_psBus->write_pci_config( pci->nBus, pci->nDevice, pci->nFunction, PCI_COMMAND, 2,
	                           d->pciCommand | PCI_COMMAND_MASTER | PCI_COMMAND_MEMORY );
	int rc = discover( d );
	if( rc < 0 )
		quiesce( d );
	d->suspended = rc < 0;
	UNLOCK( d->hLock );
	return rc;
}

void device_release( int id, int handle, void *data )
{
	HDAAudioDriver_s *d = data;
	device_suspend( id, handle, data );
	release_irq( d->sPCI.u.h0.nInterruptLine, d->nIRQHandle );
	g_psBus->write_pci_config( d->sPCI.nBus, d->sPCI.nDevice, d->sPCI.nFunction, PCI_COMMAND, 2, d->pciCommand );
	delete_semaphore( d->sStream[0].wake );
	delete_area( d->hBaseArea );
	delete_area( d->hCmdBufArea );
	release_device( d->sPCI.nHandle );
	delete_semaphore( d->hLock );
	delete_semaphore( d->response );
	kfree( d );
}
