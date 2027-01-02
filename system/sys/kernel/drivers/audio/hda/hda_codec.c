/*
 * Universal Interface for Intel High Definition Audio Codec
 *
 *	Copyright(c) 2006 Arno Klenke
 *
 * Copyright (c) 2004 Takashi Iwai <tiwai@suse.de>
 *
 *
 *  This driver is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This driver is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307 USA
 */
#include <posix/errno.h>

#include <kernel/malloc.h>
//#include <kernel/string.h>
//#include <kernel/stdlib.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/time.h>
#include <kernel/pci.h>
#include <kernel/irq.h>
#include <kernel/semaphore.h>
#include <kernel/signal.h>
#include <macros.h>

#include "hda.h"

/* Send one command to the codec and return the response */
static uint32 hda_codec_read( HDAAudioDriver_s* psDriver, int nCodec, int nNode, int nDirect,
						int nVerb, int nPara )
{
	if( hda_send_cmd( psDriver, nCodec, nNode, nDirect, nVerb, nPara ) != 0 )
		return( 0 );
	uint32 value;
	return hda_get_response( psDriver, &value ) < 0 ? 0 : value;
}

/* Return the number of subnodes of one node */
static int hda_get_subnodes( HDAAudioDriver_s* psDriver, int nCodec, int nNode, int* pnStart )
{
	uint32 nVal = hda_codec_read( psDriver, nCodec, nNode, 0, AC_VERB_PARAMETERS, AC_PAR_NODE_COUNT );
	*pnStart = ( nVal >> 16 ) & 0xff;
	return( nVal & 0xff );
}

/* Unmute output */
static int hda_unmute_output( HDAAudioDriver_s* psDriver, int nCodec, int nNode )
{
	HDANode_s* psNode = &psDriver->pasNodes[nNode-psDriver->nNodesStart];
	if( !( psNode->nWidCaps & AC_WCAP_OUT_AMP ) ) return 0;
	uint32 nVal = ( psNode->nAmpOutCaps & AC_AMPCAP_NUM_STEPS) >> AC_AMPCAP_NUM_STEPS_SHIFT;
	uint32 nOfs = ( psNode->nAmpOutCaps & AC_AMPCAP_OFFSET) >> AC_AMPCAP_OFFSET_SHIFT;
	nVal = nOfs < nVal ? nOfs : nVal;
	nVal |= AC_AMP_SET_LEFT | AC_AMP_SET_RIGHT | AC_AMP_SET_OUTPUT;
	
	hda_codec_read( psDriver, nCodec, nNode, 0, AC_VERB_SET_AMP_GAIN_MUTE, nVal );
	//printk( "%x\n", hda_codec_read( psDriver, nCodec, nNode, 0, AC_VERB_GET_AMP_GAIN_MUTE, AC_AMP_GET_LEFT | AC_AMP_GET_RIGHT | AC_AMP_GET_OUTPUT ) );
	return( 0 );	
}


/* Unmute input */
static int hda_unmute_input( HDAAudioDriver_s* psDriver, int nCodec, int nNode, int nInput )
{
	HDANode_s* psNode = &psDriver->pasNodes[nNode-psDriver->nNodesStart];
	if( !( psNode->nWidCaps & AC_WCAP_IN_AMP ) ) return 0;
	uint32 nVal = ( psNode->nAmpInCaps & AC_AMPCAP_NUM_STEPS) >> AC_AMPCAP_NUM_STEPS_SHIFT;
	uint32 offset = psNode->nAmpInCaps & AC_AMPCAP_OFFSET;
	if( offset < nVal )
		nVal = offset;
	nVal |= AC_AMP_SET_LEFT | AC_AMP_SET_RIGHT | AC_AMP_SET_INPUT | ( nInput << AC_AMP_SET_INDEX_SHIFT );
	hda_codec_read( psDriver, nCodec, nNode, 0, AC_VERB_SET_AMP_GAIN_MUTE, nVal );
	return( 0 );	
}


/* Select input */
static int hda_select_input( HDAAudioDriver_s* psDriver, int nCodec, int nNode, int nInput )
{
	//printk( "Select input %i of node %i\n", nInput, nNode );	
	hda_codec_read( psDriver, nCodec, nNode, 0, AC_VERB_SET_CONNECT_SEL, nInput );
	return( 0 );
}

/* Fill connection entries */
/* Keep the hardware connection indices, including range expansions.
 * Reject the entire list if a selector index cannot be represented. */
static void hda_parse_connections( HDAAudioDriver_s *d, int codec, HDANode_s *node )
{
	if( !( node->nWidCaps & AC_WCAP_CONN_LIST ) )
		return;
	uint32 list = hda_codec_read( d, codec, node->nNode, 0, AC_VERB_PARAMETERS, AC_PAR_CONNLIST_LEN );
	int bits = list & 128 ? 16 : 8;
	int range = 1 << ( bits - 1 );
	int previous = -1, count = 0;
	uint32 word = 0;
	for( int i = 0; i < ( list & 127 ); ++i )
	{
		if( !( i % ( 32 / bits ) ) )
			word = hda_codec_read( d, codec, node->nNode, 0, AC_VERB_GET_CONNECT_LIST, i );
		int end = word & ( range - 1 );
		int first = word & range ? previous + 1 : end;
		if( first < d->nNodesStart || end < first || end >= d->nNodesStart + d->nNodes )
			return;
		for( int n = first; n <= end; ++n )
		{
			if( count == HDA_MAX_CONNECTIONS )
				return;
			node->pasConns[count++] = &d->pasNodes[n - d->nNodesStart];
		}
		previous = end;
		word >>= bits;
	}
	node->nConns = count;
}

static void hda_parse_nodes( HDAAudioDriver_s* psDriver, int nCodec )
{
	/* Parse nodes */
	int nNodes = 0;
	int nStart = 0;
	uint32 nAmpOutCaps = hda_codec_read( psDriver, nCodec, psDriver->nFg, 0, AC_VERB_PARAMETERS, AC_PAR_AMP_OUT_CAP );
	uint32 nAmpInCaps = hda_codec_read( psDriver, nCodec, psDriver->nFg, 0, AC_VERB_PARAMETERS, AC_PAR_AMP_IN_CAP );
	int i = 0;
	nNodes = hda_get_subnodes( psDriver, nCodec, psDriver->nFg, &nStart );
	if( !nStart || !nNodes || nStart + nNodes > 128 )
		return;
	psDriver->nNodes = nNodes;
	psDriver->nNodesStart = nStart;
	printk( "%i nodes starting at %i\n", nNodes, nStart );
	psDriver->pasNodes = kmalloc( sizeof( HDANode_s ) * nNodes, MEMF_KERNEL | MEMF_CLEAR );
	if( !psDriver->pasNodes )
		return;
	uint32 pcm = hda_codec_read( psDriver, nCodec, psDriver->nFg, 0, AC_VERB_PARAMETERS, AC_PAR_PCM );
	for( i = nStart; i < nStart + nNodes; i++ )
	{
		/* Read settings */
		HDANode_s* psNode = &psDriver->pasNodes[i-nStart];
		psNode->nNode = i;
		psNode->nWidCaps = hda_codec_read( psDriver, nCodec, i, 0, AC_VERB_PARAMETERS, AC_PAR_AUDIO_WIDGET_CAP );
		psNode->nType = ( psNode->nWidCaps & AC_WCAP_TYPE) >> AC_WCAP_TYPE_SHIFT;
		

		if( psNode->nType == AC_WID_PIN )
		{
			psNode->nPinCaps = hda_codec_read( psDriver, nCodec, i, 0, AC_VERB_PARAMETERS, AC_PAR_PIN_CAP );
			psNode->nPinCtl = hda_codec_read( psDriver, nCodec, i, 0, AC_VERB_GET_PIN_WIDGET_CONTROL, 0 );
			psNode->nDefCfg = hda_codec_read( psDriver, nCodec, i, 0, AC_VERB_GET_CONFIG_DEFAULT, 0 );
			//printk( "%x %x %x\n", psNode->nPinCaps, psNode->nPinCtl, psNode->nDefCfg );
		}
		if( psNode->nWidCaps & AC_WCAP_OUT_AMP )
		{
			if( psNode->nWidCaps & AC_WCAP_AMP_OVRD )
				psNode->nAmpOutCaps = hda_codec_read( psDriver, nCodec, i, 0, AC_VERB_PARAMETERS, AC_PAR_AMP_OUT_CAP );
			else
				psNode->nAmpOutCaps = nAmpOutCaps;
			
		}
		if( psNode->nWidCaps & AC_WCAP_IN_AMP )
		{
			if( psNode->nWidCaps & AC_WCAP_AMP_OVRD )
				psNode->nAmpInCaps = hda_codec_read( psDriver, nCodec, i, 0, AC_VERB_PARAMETERS, AC_PAR_AMP_IN_CAP );
			else
				psNode->nAmpInCaps = nAmpInCaps;
		}
	}
	/* Parse connections */
	for( i = 0; i < nNodes; i++ )
	{
		HDANode_s *node = &psDriver->pasNodes[i];
		node->selected = -1;
		if( node->nWidCaps & AC_WCAP_POWER )
			hda_codec_read( psDriver, nCodec, node->nNode, 0, AC_VERB_SET_POWER_STATE, AC_PWRST_D0 );
		if( node->nType == AC_WID_AUD_OUT && ( node->nWidCaps & AC_WCAP_STEREO ) )
			node->formats = ( node->nWidCaps & AC_WCAP_FORMAT_OVRD ) ?
				hda_codec_read( psDriver, nCodec, node->nNode, 0, AC_VERB_PARAMETERS, AC_PAR_PCM ) : pcm;
		hda_parse_connections( psDriver, nCodec, node );
	}
	snooze( 10000 );
}

/* Only change selectors on a complete analogue route. Shared selectors
 * must keep their first input. Limit recursion on the kernel stack. */
static int route( HDAAudioDriver_s *d, int codec, HDANode_s *node, int depth )
{
	if( depth > 12 || node->bSearched || ( node->nWidCaps & AC_WCAP_DIGITAL ) )
		return -1;
	node->bSearched = true;
	if( node->nType == AC_WID_AUD_OUT )
	{
		if( !( node->formats & AC_SUPPCM_BITS_16 ) || !( node->formats & d->info.rates ) )
			return -1;
		d->info.rates &= node->formats;
		hda_unmute_output( d, codec, node->nNode );
		return node->nNode;
	}
	if( depth && node->nType != AC_WID_AUD_MIX && node->nType != AC_WID_AUD_SEL )
		return -1;
	bool mixer = node->nType == AC_WID_AUD_MIX;
	for( int i = 0; i < node->nConns; ++i )
	{
		if( node->selected >= 0 && node->selected != i )
			continue;
		if( mixer && i > 15 && ( node->nWidCaps & AC_WCAP_IN_AMP ) )
			continue;
		int dac = route( d, codec, node->pasConns[i], depth + 1 );
		if( dac < 0 )
			continue;
		node->selected = i;
		if( !mixer && node->nConns > 1 )
			hda_select_input( d, codec, node->nNode, i );
		hda_unmute_input( d, codec, node->nNode, mixer ? i : 0 );
		hda_unmute_output( d, codec, node->nNode );
		return dac;
	}
	return -1;
}

static void outputs( HDAAudioDriver_s *d, int codec )
{
	d->info.rates = HDA_44100 | HDA_48000;
	d->info.routes = 0;
	d->nOutputPaths = 0;
	for( int i = 0; i < d->nNodes && d->nOutputPaths < HDA_MAX_OUTPUT_PATHS; ++i )
	{
		HDANode_s *pin = &d->pasNodes[i];
		int type = ( pin->nDefCfg & AC_DEFCFG_DEVICE ) >> AC_DEFCFG_DEVICE_SHIFT;
		if( pin->nType != AC_WID_PIN || !( pin->nPinCaps & AC_PINCAP_OUT ) ||
		    ( pin->nDefCfg >> 30 ) == 1 || type > AC_JACK_HP_OUT )
			continue;
		for( int j = 0; j < d->nNodes; ++j )
			d->pasNodes[j].bSearched = false;
		int dac = route( d, codec, pin, 0 );
		if( dac < 0 )
			continue;
		int ctl = AC_PINCTL_OUT_EN;
		if( type == AC_JACK_HP_OUT && ( pin->nPinCaps & AC_PINCAP_HP_DRV ) )
			ctl |= AC_PINCTL_HP_EN;
		hda_codec_read( d, codec, pin->nNode, 0, AC_VERB_SET_PIN_WIDGET_CONTROL, ctl );
		if( pin->nPinCaps & AC_PINCAP_EAPD )
		{
			uint32 val = hda_codec_read( d, codec, pin->nNode, 0, AC_VERB_GET_EAPD_BTLENABLE, 0 );
			hda_codec_read( d, codec, pin->nNode, 0, AC_VERB_SET_EAPD_BTLENABLE, ( val & 7 ) | 2 );
		}
		d->info.routes |= 1u << type;
		d->pasOutputPaths[d->nOutputPaths++].nDacNode = dac;
	}
}

status_t hda_initialize_codec( HDAAudioDriver_s *d, int codec )
{
	int first;
	uint32 id = hda_codec_read( d, codec, 0, 0, AC_VERB_PARAMETERS, AC_PAR_VENDOR_ID );
	int groups = hda_get_subnodes( d, codec, 0, &first );
	if( !id || id == 0xffffffff || !first || first + groups > 128 )
		return -1;
	for( int i = first; i < first + groups && !d->failed; ++i )
	{
		uint32 type = hda_codec_read( d, codec, i, 0, AC_VERB_PARAMETERS, AC_PAR_FUNCTION_TYPE );
		if( ( type & AC_FGT_TYPE ) != AC_GRP_AUDIO_FUNCTION )
			continue;
		d->nFg = i;
		hda_codec_read( d, codec, i, 0, AC_VERB_SET_POWER_STATE, AC_PWRST_D0 );
		snooze( 10000 );
		hda_parse_nodes( d, codec );
		if( !d->pasNodes )
			continue;
		outputs( d, codec );
		/* The playback path needs only converter IDs after discovery. */
		kfree( d->pasNodes );
		d->pasNodes = NULL;
		if( d->nOutputPaths && !d->failed )
		{
			d->info.codec_id = id;
			return 0;
		}
	}
	return -1;
}
