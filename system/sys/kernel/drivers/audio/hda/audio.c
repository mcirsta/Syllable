/*
 *
 *  audio.c - Intel HD Audio driver. Derived from the hda alsa driver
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

/* hLock serializes writers and control operations. The interrupt takes
 * only the stream spinlock. Keep user copies and codec setup outside it. */
void hda_clear( HDAStream_s *s )
{
	spinlock_saveflags( &s->lock );
	hda_stop( s );
#ifdef HDA_TIMINGS
	typeof( s->timing ) timing;
	memcpy( &timing, &s->timing, sizeof( timing ) );
	memset( &s->timing, 0, sizeof( s->timing ) );
#endif
	s->nCIV = s->queued = s->partial = s->underruns = s->errors = 0;
	s->completed = 0;
	s->paused = s->draining = s->reset = false;
	hda_signal_refill( s );
	spinunlock_restoreflags( &s->lock );
#ifdef HDA_TIMINGS
	if( timing.interrupts )
		printk( "HDA irq=%u max_us=%u stalled=%u multi=%u pending=%u max_frames=%u gaps=%u\n",
			timing.interrupts, (uint32)timing.longest, timing.stalled, timing.coalesced,
			timing.pending, timing.deepest, timing.gaps );
	for( uint32 i = 0; i < timing.gaps && i < 8; ++i )
		printk( "HDA gap_us=%Ld irq_interval_us=%Ld frames=%u id=%u sample_us=%Ld queued=%u\n",
			timing.gap[i].at, timing.gap[i].interval, timing.gap[i].frames,
			i+1, timing.gap[i].observed, timing.gap[i].remaining );
#endif
}

int hda_reset_pcm( HDAStream_s *s, int channels, int rate, bool initial )
{
	/* A controller can coast into the next descriptor before STOP.
	 * Reset LPIB as well as software indices before reusing the ring. */
	memset( s->pBuffer, 0, s->nFragSize * s->nFragNumber );
	int rc = hda_set_format( s, channels, rate, initial );
	s->reset = rc < 0;
	s->nCIV = 0;
	return rc;
}

static uint32 hda_progress( HDAStream_s *s )
{
	uint32 bytes = s->nFragSize * s->nFragNumber;
	uint32 pos = readl( s->nIoBase + HDA_REG_SD_LPIB );
	if( !bytes || pos > bytes || !s->queued )
		return 0;
	uint32 advance = ( pos + bytes - s->nCIV * s->nFragSize ) % bytes;
	return advance < s->queued ? advance : s->queued;
}

HDAPosition_s hda_position( HDAStream_s *s )
{
	HDAPosition_s pos = { 0 };
	spinlock_saveflags( &s->lock );
	uint32 frame = 2 * s->nChannels;
	uint32 advance = hda_progress( s );
	pos.observed_us = get_system_time();
#ifdef HDA_TIMINGS
	/* Count position samples ahead of the last retired descriptor. */
	if( s->bIsActive && advance >= s->nFragSize )
		++s->timing.pending;
#endif
	pos.played = s->completed + advance / frame;
	pos.queued = ( s->queued + s->partial ) / frame - advance / frame;
#ifdef HDA_TIMINGS
	s->timing.observed = pos.observed_us;
	s->timing.remaining = pos.queued;
#endif
	pos.running = s->bIsActive;
	pos.underruns = s->underruns;
	pos.errors = s->errors;
	spinunlock_restoreflags( &s->lock );
	return pos;
}

void hda_pcm_interrupt( HDAStream_s *s )
{
	spinlock_saveflags( &s->lock );
	uint8 status = readb( s->nIoBase + HDA_REG_SD_STS );
	writeb( status & SD_INT_MASK, s->nIoBase + HDA_REG_SD_STS );
	if( s->bIsActive && ( status & SD_INT_MASK ) )
	{
		if( status & ( SD_INT_DESC_ERR | SD_INT_FIFO_ERR ) )
			++s->errors;
		uint32 before = s->queued;
		uint32 advance = hda_progress( s );
#ifdef HDA_TIMINGS
		int64 stamp = get_system_time();
		if( s->timing.last && stamp-s->timing.last > s->timing.longest )
			s->timing.longest = stamp-s->timing.last;
		int64 interval = s->timing.last ? stamp-s->timing.last : 0;
		s->timing.last = stamp;
		++s->timing.interrupts;
		s->timing.stalled += !advance;
		s->timing.coalesced += advance >= 2*s->nFragSize;
		uint32 frames = advance / ( 2 * s->nChannels );
		if( frames > s->timing.deepest )
			s->timing.deepest = frames;
#endif
		while( s->queued && ( advance >= s->nFragSize || advance == s->queued ) )
		{
			uint32 n = s->queued < s->nFragSize ? s->queued : s->nFragSize;
			s->completed += n / ( 2 * s->nChannels );
			s->queued -= n;
			advance -= n;
			s->nCIV = ( s->nCIV + 1 ) % s->nFragNumber;
		}
		if( !s->queued || s->errors )
		{
			hda_stop( s );
			s->reset = true;
			if( !s->draining && !s->errors && !s->interrupted )
				++s->underruns;
#ifdef HDA_TIMINGS
			if( s->underruns != s->timing.gaps )
			{
				uint32 i = s->timing.gaps;
				if( i < 8 )
				{
					s->timing.gap[i].at = stamp;
					s->timing.gap[i].interval = interval;
					s->timing.gap[i].frames = frames;
					s->timing.gap[i].observed = s->timing.observed;
					s->timing.gap[i].remaining = s->timing.remaining;
				}
				s->timing.gaps = s->underruns;
			}
			s->timing.last = 0;
#endif
		}
		hda_signal_refill( s );
		/* A stuck controller can repeat an interrupt without moving LPIB.
		 * Leave the writer's timeout intact until there is actual space. */
		if( before != s->queued || s->errors )
			wakeup_sem( s->wake, false );
	}
	spinunlock_restoreflags( &s->lock );
}

/* Submit one period. The last one may contain zero padding which does
 * not count towards played frames. Sleep atomically with the space check. */
static int hda_submit( HDAStream_s *s, bool last )
{
	for( ;; )
	{
		uint32 flags = spinlock_disable( &s->lock );
		if( s->interrupted || s->errors || s->paused )
		{
			spinunlock_enable( &s->lock, flags );
			return s->paused ? -EAGAIN : -EIO;
		}
		if( s->reset && s->partial )
		{
			spinunlock_enable( &s->lock, flags );
			int rc = hda_reset_pcm( s, s->nChannels, s->nSampleRate, false );
			if( rc < 0 )
				return rc;
			continue;
		}
		if( s->queued < 5 * s->nFragSize )
		{
			if( s->partial )
			{
				uint32 slot = ( s->nCIV + s->queued / s->nFragSize ) % s->nFragNumber;
				uint8 *dest = s->pBuffer + slot * s->nFragSize;
				memcpy( dest, s->tail, s->partial );
				memset( dest + s->partial, 0, s->nFragSize - s->partial );
				s->queued += s->partial;
				s->partial = 0;
			}
			s->draining = last;
			if( s->queued >= 3 * s->nFragSize || ( last && s->queued ) )
				hda_start( s );
			spinunlock_enable( &s->lock, flags );
			return 0;
		}
		int rc = spinunlock_and_suspend( s->wake, &s->lock, flags, 1000000 );
		if( rc < 0 )
			return rc;
	}
}

int hda_pcm_write( HDAStream_s *s, const uint8 *data, size_t size )
{
	if( size % ( 2 * s->nChannels ) || s->paused || s->draining )
		return -EINVAL;
	size_t done = 0;
	while( done < size )
	{
		size_t n = s->nFragSize - s->partial;
		if( n > size - done )
			n = size - done;
		if( memcpy_from_user( s->tail + s->partial, data + done, n ) < 0 )
			return done ? (int)done : -EFAULT;
		s->partial += n;
		if( s->partial == s->nFragSize )
		{
			int rc = hda_submit( s, false );
			if( rc < 0 )
			{
				s->partial -= n;
				return done ? (int)done : rc;
			}
		}
		done += n;
	}
	return done;
}

int hda_drain( HDAStream_s *s )
{
	int rc = hda_submit( s, true );
	while( rc >= 0 )
	{
		uint32 flags = spinlock_disable( &s->lock );
		if( s->interrupted || !s->queued || s->errors )
		{
			s->draining = false;
			spinunlock_enable( &s->lock, flags );
			return s->interrupted || s->errors ? -EIO : 0;
		}
		rc = spinunlock_and_suspend( s->wake, &s->lock, flags, 1000000 );
	}
	return rc;
}
