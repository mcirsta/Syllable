/*
 *  The Syllable application server
 *  Copyright (C) 1999 - 2000 Kurt Skauen
 *  Copyright (C) 2005 Arno Klenke
 *  Copyright (C) 1997-2004 Sam Lantinga (SDL Code)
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
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include <syllable/types.h>
#include <syllable/sysinfo.h>

#include "server.h"
#include "ddriver.h"
#include "sfont.h"
#include "bitmap.h"
#include "sprite.h"



#include <gui/bitmap.h>

using namespace os;

#define RAS_OFFSET8( ptr, x, y, bpl )  (((uint8_t*)(ptr)) + (x) + (y) * (bpl))
#define RAS_OFFSET16( ptr, x, y, bpl ) ((uint16_t*)(((uint8_t*)(ptr)) + (x*2) + (y) * (bpl)))
#define RAS_OFFSET32( ptr, x, y, bpl ) ((uint32_t*)(((uint8_t*)(ptr)) + (x*4) + (y) * (bpl)))

#include "scale.h"
#include "blend.h"
#include "ddriver_mmx.cpp"

Color32_s g_asDefaultPallette[] = {
	Color32_s( 0x00, 0x00, 0x00, 0xff ),	// 0
	Color32_s( 0x08, 0x08, 0x08, 0xff ),
	Color32_s( 0x10, 0x10, 0x10, 0xff ),
	Color32_s( 0x18, 0x18, 0x18, 0xff ),
	Color32_s( 0x20, 0x20, 0x20, 0xff ),
	Color32_s( 0x28, 0x28, 0x28, 0xff ),	// 5
	Color32_s( 0x30, 0x30, 0x30, 0xff ),
	Color32_s( 0x38, 0x38, 0x38, 0xff ),
	Color32_s( 0x40, 0x40, 0x40, 0xff ),
	Color32_s( 0x48, 0x48, 0x48, 0xff ),
	Color32_s( 0x50, 0x50, 0x50, 0xff ),	// 10
	Color32_s( 0x58, 0x58, 0x58, 0xff ),
	Color32_s( 0x60, 0x60, 0x60, 0xff ),
	Color32_s( 0x68, 0x68, 0x68, 0xff ),
	Color32_s( 0x70, 0x70, 0x70, 0xff ),
	Color32_s( 0x78, 0x78, 0x78, 0xff ),	// 15
	Color32_s( 0x80, 0x80, 0x80, 0xff ),
	Color32_s( 0x88, 0x88, 0x88, 0xff ),
	Color32_s( 0x90, 0x90, 0x90, 0xff ),
	Color32_s( 0x98, 0x98, 0x98, 0xff ),
	Color32_s( 0xa0, 0xa0, 0xa0, 0xff ),	// 20
	Color32_s( 0xa8, 0xa8, 0xa8, 0xff ),
	Color32_s( 0xb0, 0xb0, 0xb0, 0xff ),
	Color32_s( 0xb8, 0xb8, 0xb8, 0xff ),
	Color32_s( 0xc0, 0xc0, 0xc0, 0xff ),
	Color32_s( 0xc8, 0xc8, 0xc8, 0xff ),	// 25
	Color32_s( 0xd0, 0xd0, 0xd0, 0xff ),
	Color32_s( 0xd9, 0xd9, 0xd9, 0xff ),
	Color32_s( 0xe2, 0xe2, 0xe2, 0xff ),
	Color32_s( 0xeb, 0xeb, 0xeb, 0xff ),
	Color32_s( 0xf5, 0xf5, 0xf5, 0xff ),	// 30
	Color32_s( 0xfe, 0xfe, 0xfe, 0xff ),
	Color32_s( 0x00, 0x00, 0xff, 0xff ),
	Color32_s( 0x00, 0x00, 0xe5, 0xff ),
	Color32_s( 0x00, 0x00, 0xcc, 0xff ),
	Color32_s( 0x00, 0x00, 0xb3, 0xff ),	// 35
	Color32_s( 0x00, 0x00, 0x9a, 0xff ),
	Color32_s( 0x00, 0x00, 0x81, 0xff ),
	Color32_s( 0x00, 0x00, 0x69, 0xff ),
	Color32_s( 0x00, 0x00, 0x50, 0xff ),
	Color32_s( 0x00, 0x00, 0x37, 0xff ),	// 40
	Color32_s( 0x00, 0x00, 0x1e, 0xff ),
	Color32_s( 0xff, 0x00, 0x00, 0xff ),
	Color32_s( 0xe4, 0x00, 0x00, 0xff ),
	Color32_s( 0xcb, 0x00, 0x00, 0xff ),
	Color32_s( 0xb2, 0x00, 0x00, 0xff ),	// 45
	Color32_s( 0x99, 0x00, 0x00, 0xff ),
	Color32_s( 0x80, 0x00, 0x00, 0xff ),
	Color32_s( 0x69, 0x00, 0x00, 0xff ),
	Color32_s( 0x50, 0x00, 0x00, 0xff ),
	Color32_s( 0x37, 0x00, 0x00, 0xff ),	// 50
	Color32_s( 0x1e, 0x00, 0x00, 0xff ),
	Color32_s( 0x00, 0xff, 0x00, 0xff ),
	Color32_s( 0x00, 0xe4, 0x00, 0xff ),
	Color32_s( 0x00, 0xcb, 0x00, 0xff ),
	Color32_s( 0x00, 0xb2, 0x00, 0xff ),	// 55
	Color32_s( 0x00, 0x99, 0x00, 0xff ),
	Color32_s( 0x00, 0x80, 0x00, 0xff ),
	Color32_s( 0x00, 0x69, 0x00, 0xff ),
	Color32_s( 0x00, 0x50, 0x00, 0xff ),
	Color32_s( 0x00, 0x37, 0x00, 0xff ),	// 60
	Color32_s( 0x00, 0x1e, 0x00, 0xff ),
	Color32_s( 0x00, 0x98, 0x33, 0xff ),
	Color32_s( 0xff, 0xff, 0xff, 0xff ),
	Color32_s( 0xcb, 0xff, 0xff, 0xff ),
	Color32_s( 0xcb, 0xff, 0xcb, 0xff ),	// 65
	Color32_s( 0xcb, 0xff, 0x98, 0xff ),
	Color32_s( 0xcb, 0xff, 0x66, 0xff ),
	Color32_s( 0xcb, 0xff, 0x33, 0xff ),
	Color32_s( 0xcb, 0xff, 0x00, 0xff ),
	Color32_s( 0x98, 0xff, 0xff, 0xff ),
	Color32_s( 0x98, 0xff, 0xcb, 0xff ),
	Color32_s( 0x98, 0xff, 0x98, 0xff ),
	Color32_s( 0x98, 0xff, 0x66, 0xff ),
	Color32_s( 0x98, 0xff, 0x33, 0xff ),
	Color32_s( 0x98, 0xff, 0x00, 0xff ),
	Color32_s( 0x66, 0xff, 0xff, 0xff ),
	Color32_s( 0x66, 0xff, 0xcb, 0xff ),
	Color32_s( 0x66, 0xff, 0x98, 0xff ),
	Color32_s( 0x66, 0xff, 0x66, 0xff ),
	Color32_s( 0x66, 0xff, 0x33, 0xff ),
	Color32_s( 0x66, 0xff, 0x00, 0xff ),
	Color32_s( 0x33, 0xff, 0xff, 0xff ),
	Color32_s( 0x33, 0xff, 0xcb, 0xff ),
	Color32_s( 0x33, 0xff, 0x98, 0xff ),
	Color32_s( 0x33, 0xff, 0x66, 0xff ),
	Color32_s( 0x33, 0xff, 0x33, 0xff ),
	Color32_s( 0x33, 0xff, 0x00, 0xff ),
	Color32_s( 0xff, 0x98, 0xff, 0xff ),
	Color32_s( 0xff, 0x98, 0xcb, 0xff ),
	Color32_s( 0xff, 0x98, 0x98, 0xff ),
	Color32_s( 0xff, 0x98, 0x66, 0xff ),
	Color32_s( 0xff, 0x98, 0x33, 0xff ),
	Color32_s( 0xff, 0x98, 0x00, 0xff ),
	Color32_s( 0x00, 0x66, 0xff, 0xff ),
	Color32_s( 0x00, 0x66, 0xcb, 0xff ),
	Color32_s( 0xcb, 0xcb, 0xff, 0xff ),
	Color32_s( 0xcb, 0xcb, 0xcb, 0xff ),
	Color32_s( 0xcb, 0xcb, 0x98, 0xff ),
	Color32_s( 0xcb, 0xcb, 0x66, 0xff ),
	Color32_s( 0xcb, 0xcb, 0x33, 0xff ),
	Color32_s( 0xcb, 0xcb, 0x00, 0xff ),
	Color32_s( 0x98, 0xcb, 0xff, 0xff ),
	Color32_s( 0x98, 0xcb, 0xcb, 0xff ),
	Color32_s( 0x98, 0xcb, 0x98, 0xff ),
	Color32_s( 0x98, 0xcb, 0x66, 0xff ),
	Color32_s( 0x98, 0xcb, 0x33, 0xff ),
	Color32_s( 0x98, 0xcb, 0x00, 0xff ),
	Color32_s( 0x66, 0xcb, 0xff, 0xff ),
	Color32_s( 0x66, 0xcb, 0xcb, 0xff ),
	Color32_s( 0x66, 0xcb, 0x98, 0xff ),
	Color32_s( 0x66, 0xcb, 0x66, 0xff ),
	Color32_s( 0x66, 0xcb, 0x33, 0xff ),
	Color32_s( 0x66, 0xcb, 0x00, 0xff ),
	Color32_s( 0x33, 0xcb, 0xff, 0xff ),
	Color32_s( 0x33, 0xcb, 0xcb, 0xff ),
	Color32_s( 0x33, 0xcb, 0x98, 0xff ),
	Color32_s( 0x33, 0xcb, 0x66, 0xff ),
	Color32_s( 0x33, 0xcb, 0x33, 0xff ),
	Color32_s( 0x33, 0xcb, 0x00, 0xff ),
	Color32_s( 0xff, 0x66, 0xff, 0xff ),
	Color32_s( 0xff, 0x66, 0xcb, 0xff ),
	Color32_s( 0xff, 0x66, 0x98, 0xff ),
	Color32_s( 0xff, 0x66, 0x66, 0xff ),
	Color32_s( 0xff, 0x66, 0x33, 0xff ),
	Color32_s( 0xff, 0x66, 0x00, 0xff ),
	Color32_s( 0x00, 0x66, 0x98, 0xff ),
	Color32_s( 0x00, 0x66, 0x66, 0xff ),
	Color32_s( 0xcb, 0x98, 0xff, 0xff ),
	Color32_s( 0xcb, 0x98, 0xcb, 0xff ),
	Color32_s( 0xcb, 0x98, 0x98, 0xff ),
	Color32_s( 0xcb, 0x98, 0x66, 0xff ),
	Color32_s( 0xcb, 0x98, 0x33, 0xff ),
	Color32_s( 0xcb, 0x98, 0x00, 0xff ),
	Color32_s( 0x98, 0x98, 0xff, 0xff ),
	Color32_s( 0x98, 0x98, 0xcb, 0xff ),
	Color32_s( 0x98, 0x98, 0x98, 0xff ),
	Color32_s( 0x98, 0x98, 0x66, 0xff ),
	Color32_s( 0x98, 0x98, 0x33, 0xff ),
	Color32_s( 0x98, 0x98, 0x00, 0xff ),
	Color32_s( 0x66, 0x98, 0xff, 0xff ),
	Color32_s( 0x66, 0x98, 0xcb, 0xff ),
	Color32_s( 0x66, 0x98, 0x98, 0xff ),
	Color32_s( 0x66, 0x98, 0x66, 0xff ),
	Color32_s( 0x66, 0x98, 0x33, 0xff ),
	Color32_s( 0x66, 0x98, 0x00, 0xff ),
	Color32_s( 0x33, 0x98, 0xff, 0xff ),
	Color32_s( 0x33, 0x98, 0xcb, 0xff ),
	Color32_s( 0x33, 0x98, 0x98, 0xff ),
	Color32_s( 0x33, 0x98, 0x66, 0xff ),
	Color32_s( 0x33, 0x98, 0x33, 0xff ),
	Color32_s( 0x33, 0x98, 0x00, 0xff ),
	Color32_s( 0xe6, 0x86, 0x00, 0xff ),
	Color32_s( 0xff, 0x33, 0xcb, 0xff ),
	Color32_s( 0xff, 0x33, 0x98, 0xff ),
	Color32_s( 0xff, 0x33, 0x66, 0xff ),
	Color32_s( 0xff, 0x33, 0x33, 0xff ),
	Color32_s( 0xff, 0x33, 0x00, 0xff ),
	Color32_s( 0x00, 0x66, 0x33, 0xff ),
	Color32_s( 0x00, 0x66, 0x00, 0xff ),
	Color32_s( 0xcb, 0x66, 0xff, 0xff ),
	Color32_s( 0xcb, 0x66, 0xcb, 0xff ),
	Color32_s( 0xcb, 0x66, 0x98, 0xff ),
	Color32_s( 0xcb, 0x66, 0x66, 0xff ),
	Color32_s( 0xcb, 0x66, 0x33, 0xff ),
	Color32_s( 0xcb, 0x66, 0x00, 0xff ),
	Color32_s( 0x98, 0x66, 0xff, 0xff ),
	Color32_s( 0x98, 0x66, 0xcb, 0xff ),
	Color32_s( 0x98, 0x66, 0x98, 0xff ),
	Color32_s( 0x98, 0x66, 0x66, 0xff ),
	Color32_s( 0x98, 0x66, 0x33, 0xff ),
	Color32_s( 0x98, 0x66, 0x00, 0xff ),
	Color32_s( 0x66, 0x66, 0xff, 0xff ),
	Color32_s( 0x66, 0x66, 0xcb, 0xff ),
	Color32_s( 0x66, 0x66, 0x98, 0xff ),
	Color32_s( 0x66, 0x66, 0x66, 0xff ),
	Color32_s( 0x66, 0x66, 0x33, 0xff ),
	Color32_s( 0x66, 0x66, 0x00, 0xff ),
	Color32_s( 0x33, 0x66, 0xff, 0xff ),
	Color32_s( 0x33, 0x66, 0xcb, 0xff ),
	Color32_s( 0x33, 0x66, 0x98, 0xff ),
	Color32_s( 0x33, 0x66, 0x66, 0xff ),
	Color32_s( 0x33, 0x66, 0x33, 0xff ),
	Color32_s( 0x33, 0x66, 0x00, 0xff ),
	Color32_s( 0xff, 0x00, 0xff, 0xff ),
	Color32_s( 0xff, 0x00, 0xcb, 0xff ),
	Color32_s( 0xff, 0x00, 0x98, 0xff ),
	Color32_s( 0xff, 0x00, 0x66, 0xff ),
	Color32_s( 0xff, 0x00, 0x33, 0xff ),
	Color32_s( 0xff, 0xaf, 0x13, 0xff ),
	Color32_s( 0x00, 0x33, 0xff, 0xff ),
	Color32_s( 0x00, 0x33, 0xcb, 0xff ),
	Color32_s( 0xcb, 0x33, 0xff, 0xff ),
	Color32_s( 0xcb, 0x33, 0xcb, 0xff ),
	Color32_s( 0xcb, 0x33, 0x98, 0xff ),
	Color32_s( 0xcb, 0x33, 0x66, 0xff ),
	Color32_s( 0xcb, 0x33, 0x33, 0xff ),
	Color32_s( 0xcb, 0x33, 0x00, 0xff ),
	Color32_s( 0x98, 0x33, 0xff, 0xff ),
	Color32_s( 0x98, 0x33, 0xcb, 0xff ),
	Color32_s( 0x98, 0x33, 0x98, 0xff ),
	Color32_s( 0x98, 0x33, 0x66, 0xff ),
	Color32_s( 0x98, 0x33, 0x33, 0xff ),
	Color32_s( 0x98, 0x33, 0x00, 0xff ),
	Color32_s( 0x66, 0x33, 0xff, 0xff ),
	Color32_s( 0x66, 0x33, 0xcb, 0xff ),
	Color32_s( 0x66, 0x33, 0x98, 0xff ),
	Color32_s( 0x66, 0x33, 0x66, 0xff ),
	Color32_s( 0x66, 0x33, 0x33, 0xff ),
	Color32_s( 0x66, 0x33, 0x00, 0xff ),
	Color32_s( 0x33, 0x33, 0xff, 0xff ),
	Color32_s( 0x33, 0x33, 0xcb, 0xff ),
	Color32_s( 0x33, 0x33, 0x98, 0xff ),
	Color32_s( 0x33, 0x33, 0x66, 0xff ),
	Color32_s( 0x33, 0x33, 0x33, 0xff ),
	Color32_s( 0x33, 0x33, 0x00, 0xff ),
	Color32_s( 0xff, 0xcb, 0x66, 0xff ),
	Color32_s( 0xff, 0xcb, 0x98, 0xff ),
	Color32_s( 0xff, 0xcb, 0xcb, 0xff ),
	Color32_s( 0xff, 0xcb, 0xff, 0xff ),
	Color32_s( 0x00, 0x33, 0x98, 0xff ),
	Color32_s( 0x00, 0x33, 0x66, 0xff ),
	Color32_s( 0x00, 0x33, 0x33, 0xff ),
	Color32_s( 0x00, 0x33, 0x00, 0xff ),
	Color32_s( 0xcb, 0x00, 0xff, 0xff ),
	Color32_s( 0xcb, 0x00, 0xcb, 0xff ),
	Color32_s( 0xcb, 0x00, 0x98, 0xff ),
	Color32_s( 0xcb, 0x00, 0x66, 0xff ),
	Color32_s( 0xcb, 0x00, 0x33, 0xff ),
	Color32_s( 0xff, 0xe3, 0x46, 0xff ),
	Color32_s( 0x98, 0x00, 0xff, 0xff ),
	Color32_s( 0x98, 0x00, 0xcb, 0xff ),
	Color32_s( 0x98, 0x00, 0x98, 0xff ),
	Color32_s( 0x98, 0x00, 0x66, 0xff ),
	Color32_s( 0x98, 0x00, 0x33, 0xff ),
	Color32_s( 0x98, 0x00, 0x00, 0xff ),
	Color32_s( 0x66, 0x00, 0xff, 0xff ),
	Color32_s( 0x66, 0x00, 0xcb, 0xff ),
	Color32_s( 0x66, 0x00, 0x98, 0xff ),
	Color32_s( 0x66, 0x00, 0x66, 0xff ),
	Color32_s( 0x66, 0x00, 0x33, 0xff ),
	Color32_s( 0x66, 0x00, 0x00, 0xff ),
	Color32_s( 0x33, 0x00, 0xff, 0xff ),
	Color32_s( 0x33, 0x00, 0xcb, 0xff ),
	Color32_s( 0x33, 0x00, 0x98, 0xff ),
	Color32_s( 0x33, 0x00, 0x66, 0xff ),
	Color32_s( 0x33, 0x00, 0x33, 0xff ),
	Color32_s( 0x33, 0x00, 0x00, 0xff ),
	Color32_s( 0xff, 0xcb, 0x33, 0xff ),
	Color32_s( 0xff, 0xcb, 0x00, 0xff ),
	Color32_s( 0xff, 0xff, 0x00, 0xff ),
	Color32_s( 0xff, 0xff, 0x33, 0xff ),
	Color32_s( 0xff, 0xff, 0x66, 0xff ),
	Color32_s( 0xff, 0xff, 0x98, 0xff ),
	Color32_s( 0xff, 0xff, 0xcb, 0xff ),
	Color32_s( 0xff, 0xff, 0xff, 0xff )
};

static bool g_bUseMMX = false;
static const pixels::Ops *g_psPixels = &pixels::fallback;

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

DisplayDriver::DisplayDriver():m_cCursorHotSpot( 0, 0 )
{
	m_pcMouseImage = NULL;
	m_pcMouseSprite = NULL;
	m_psFirstMemObj = NULL;

	/* Conversions, glyphs and blending still use the MMX helpers. */
	system_info sSysInfo;
	if( get_system_info( &sSysInfo ) == 0 )
	{
		g_bUseMMX = ( sSysInfo.nCPUType & CPU_FEATURE_MMX ) != 0;
		g_psPixels = &pixels::selectOps( sSysInfo.nCPUType );
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

DisplayDriver::~DisplayDriver()
{
	delete m_pcMouseSprite;
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void DisplayDriver::Close( void )
{
}

/** Get offset between raster-area start and frame-buffer start
 * \par Description:
 *	Should return the offset from the frame-buffer area's logical
 *	address to the actual start of the frame-buffer.
 * \par Warning:
 * \return
 * \sa
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/


int DisplayDriver::GetFramebufferOffset()
{
	return ( 0 );
}

/* Changes the pointer's image; a pointer that is hidden stays hidden, and
 * MouseOn() shows it */
void DisplayDriver::SetCursorBitmap( mouse_ptr_mode eMode, const IPoint & cHotSpot, const void *pRaster, int nWidth, int nHeight )
{
	bool bVisible = m_pcMouseSprite != NULL;

	SrvSprite::Hide();

	m_cCursorHotSpot = cHotSpot;
	delete m_pcMouseSprite;
	m_pcMouseSprite = NULL;

	if( m_pcMouseImage != NULL )
	{
		m_pcMouseImage->Release();
	}
	if( eMode == MPTR_RGB32 ) 
	{
		m_pcMouseImage = new SrvBitmap( nWidth, nHeight, CS_RGB32 );
		memcpy( m_pcMouseImage->m_pRaster, pRaster, nWidth * nHeight * 4 );
	}
	else
	{
		m_pcMouseImage = new SrvBitmap( nWidth, nHeight, CS_CMAP8 );

		uint8_t *pDstRaster = m_pcMouseImage->m_pRaster;
		const uint8_t *pSrcRaster = static_cast < const uint8_t *>( pRaster );

		for( int i = 0; i < nWidth * nHeight; ++i )
		{
			uint8_t anPalette[] = { 255, 0, 0, 63 };
			if( pSrcRaster[i] < 4 )
			{
				pDstRaster[i] = anPalette[pSrcRaster[i]];
			}
			else
			{
				pDstRaster[i] = 255;
			}
		}
	}
	if( bVisible )
	{
		m_pcMouseSprite = new SrvSprite( IRect( 0, 0, nWidth - 1, nHeight - 1 ), m_cMousePos, m_cCursorHotSpot, g_pcScreenBitmap, m_pcMouseImage, true );
	}
	SrvSprite::Unhide();
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void DisplayDriver::MouseOn( void )
{
	if( m_pcMouseSprite == NULL )
	{
		m_pcMouseSprite = new SrvSprite( IRect( 0, 0, m_pcMouseImage->m_nWidth - 1, m_pcMouseImage->m_nHeight - 1 ), m_cMousePos, m_cCursorHotSpot, g_pcScreenBitmap, m_pcMouseImage, true );
	}
	else
	{
		fprintf( stderr, "Warning: DisplayDriver::MouseOn() called while mouse visible\n" );
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void DisplayDriver::MouseOff( void )
{
	if( m_pcMouseSprite == NULL )
	{
		fprintf( stderr, "Warning: VDisplayDriver::MouseOff() called while mouse hidden\n" );
	}
	delete m_pcMouseSprite;

	m_pcMouseSprite = NULL;
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void DisplayDriver::SetMousePos( IPoint cNewPos )
{
	if( m_pcMouseSprite != NULL )
	{
		m_pcMouseSprite->MoveTo( cNewPos );
	}
	m_cMousePos = cNewPos;
}


/** Locks source and destination bitmaps when they are accessed by the software
 * renderer.
 * \par Description:
 * Called before the software renderer accesses bitmaps. After this call all pending
 * drawing operations of the graphics card have to be finished and written back to 
 * video memory. 
 * \par
 * \param pcDstBitMap - Destination bitmap.
 * \param pcSrcBitmap - Source bitmap. Might be NULL.
 * \param cSrcRect - Source rectangle.
 * \param cDstRect - Destination rectangle.
 * \sa UnlockBitmap()
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
 
void DisplayDriver::LockBitmap( SrvBitmap* pcDstBitmap, SrvBitmap* pcSrcBitmap, os::IRect cSrcRect, os::IRect cDstRect )
{
#ifdef SYLLABLE_RENDER_STATS
	if( pcDstBitmap == g_pcScreenBitmap && cDstRect.IsValid() )
	{
		long long pixels = ( cDstRect.Width() + 1LL ) * ( cDstRect.Height() + 1LL );
		++g_sRenderStats.rects;
		g_sRenderStats.pixels += pixels;
		if( pcSrcBitmap )
			g_sRenderStats.copies += pixels;
	}
#endif
}


/** Unlocks source and destination bitmaps after they have been accessed by the software
 * renderer.
 * \par Description:
 * Called after the software renderer has finished drawing from/to this bitmaps.
 * \par
 * \param pcDstBitMap - Destination bitmap.
 * \param pcSrcBitmap - Source bitmap. Might be NULL.
 * \param cSrcRect - Source rectangle.
 * \param cDstRect - Destination rectangle.
 * \sa LockBitmap()
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
 
void DisplayDriver::UnlockBitmap( SrvBitmap* pcDstBitmap, SrvBitmap* pcSrcBitmap, os::IRect cSrcRect, os::IRect cDstRect )
{
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void DisplayDriver::FillBlit16( uint16_t *pDst, int nMod, int W, int H, uint16_t nColor )
{
	int X, Y;
	
	bool bAddLast = false;
	if( W & 1 )
	{
		bAddLast = true;
		W -= 1;
	}
	
	for( Y = 0; Y < H; Y++ )
	{
		uint32_t* pDstConvert = (uint32_t*)pDst;
		for( X = 0; X < W / 2; X++ )
		{
			
			*pDstConvert++ = nColor << 16 | nColor;
			pDst += 2;
		}
		if( bAddLast )
		{
			*pDst++ = nColor;
		}		
		pDst += nMod;
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void DisplayDriver::FillBlit32( uint32_t *pDst, int nMod, int W, int H, uint32_t nColor )
{
	g_psPixels->fill( pDst, ( W + nMod ) * 4, W, H, nColor );
}

void DisplayDriver::FillAlpha16( uint16_t *pDst, int nMod, int W, int H, uint32_t nColor )
{
	unsigned nAlpha = nColor >> 27;
	
	for( int y = 0; y < H; ++y )
	{
		for( int x = 0; x < W; ++x )
		{
			uint32_t nSrcColor = nColor;	
			if( nAlpha == ( 0xff >> 3 ) ) {
				*pDst = ( nSrcColor >> 8 & 0xf800 ) + ( nSrcColor >> 5 & 0x7e0 ) 
						+ ( nSrcColor >> 3  & 0x1f );
			} else if( nAlpha != 0x00 ) {
				uint32_t nDstColor = *pDst;
				nSrcColor = ( ( nSrcColor & 0xfc00 ) << 11 ) + ( nSrcColor >> 8 & 0xf800 )
					      + ( nSrcColor >> 3 & 0x1f );
				nDstColor = ( nDstColor | nDstColor << 16 ) & 0x07e0f81f;
				nDstColor += ( nSrcColor - nDstColor ) * nAlpha >> 5;
				nDstColor &= 0x07e0f81f;
				*pDst = nDstColor | nDstColor >> 16;
			}		
			pDst++;
		}
		pDst += nMod;
	}
}
void DisplayDriver::FillAlpha32( uint32_t *pDst, int nMod, int W, int H, uint32_t nColor, uint32_t nFlags )
{
	if( !( nColor >> 24 ) )
		return;
	if( g_psPixels == &pixels::sse2 && W >= 4 )
		return pixels::fillAlphaSSE2( pDst, ( W + nMod ) * 4, W, H, nColor, nFlags & Bitmap::NO_ALPHA_CHANNEL );
	if( g_bUseMMX )
	{
		mmx_fill_alpha32( pDst, nMod, W, H, nColor, nFlags );
		return;
	}
	
	uint32_t nAlpha = nColor >> 24;
	bool bNoAlphaChannel = nFlags & Bitmap::NO_ALPHA_CHANNEL;
	for( int y = 0; y < H; ++y )
	{
		for( int x = 0; x < W; ++x )
		{
			if( nAlpha == 0xff )
			{
				if( bNoAlphaChannel )
					*pDst = ( 0xff000000 ) | ( nColor & 0x00ffffff );
				else
					*pDst = ( *pDst & 0xff000000 ) | ( nColor & 0x00ffffff );
			}
			else
			{
				uint32_t nSrcColor = nColor;			
				uint32_t nDstColor = *pDst;
				uint32_t nSrc1;
				uint32_t nDst1;
				uint32_t nDstAlpha = nDstColor & 0xff000000;

				nSrc1 = nSrcColor & 0xff00ff;
				nDst1 = nDstColor & 0xff00ff;
				nDst1 = ( nDst1 + ( ( nSrc1 - nDst1 ) * nAlpha >> 8 ) ) & 0xff00ff;
				nSrcColor &= 0xff00;
				nDstColor &= 0xff00;
				nDstColor = ( nDstColor + ( ( nSrcColor - nDstColor ) * nAlpha >> 8)) & 0xff00;
				*pDst = nDst1 | nDstColor | nDstAlpha;
			}
			pDst++;
		}
		pDst = pDst + nMod;
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

bool DisplayDriver::FillRect( SrvBitmap * pcBitmap, const IRect & cRect, const Color32_s & sColor, int nMode )
{
	int BltX, BltY, BltW, BltH;
	
	BltX = cRect.left;
	BltY = cRect.top;
	BltW = cRect.Width() + 1;
	BltH = cRect.Height() + 1;
	
	LockBitmap( pcBitmap, NULL, IRect(), cRect );
	
	switch ( pcBitmap->m_eColorSpc )
	{
	case CS_RGB16:
		if( nMode == DM_BLEND )
			FillAlpha16( ( uint16_t * )&pcBitmap->m_pRaster[BltY * pcBitmap->m_nBytesPerLine + BltX * 2], pcBitmap->m_nBytesPerLine / 2 - BltW, BltW, BltH, sColor );
		else
			FillBlit16( ( uint16_t * )&pcBitmap->m_pRaster[BltY * pcBitmap->m_nBytesPerLine + BltX * 2], pcBitmap->m_nBytesPerLine / 2 - BltW, BltW, BltH, COL_TO_RGB16( sColor ) );
		break;
	case CS_RGB32:
	case CS_RGBA32:
		if( nMode == DM_BLEND )
			FillAlpha32( ( uint32_t * )&pcBitmap->m_pRaster[BltY * pcBitmap->m_nBytesPerLine + BltX * 4], pcBitmap->m_nBytesPerLine / 4 - BltW, BltW, BltH, sColor, pcBitmap->m_nFlags );
		else
			FillBlit32( ( uint32_t * )&pcBitmap->m_pRaster[BltY * pcBitmap->m_nBytesPerLine + BltX * 4], pcBitmap->m_nBytesPerLine / 4 - BltW, BltW, BltH, COL_TO_RGB32( sColor ) );
		break;
	default:
		fprintf( stderr, "DisplayDriver::FillRect() unknown color space %d\n", pcBitmap->m_eColorSpc );
	}
	
	UnlockBitmap( pcBitmap, NULL, IRect(), cRect );

	return ( true );
}


//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

static inline void copy_bitmap( SrvBitmap *dst, SrvBitmap *src, const IRect &rect, const IPoint &pos, int pixelSize )
{
	int width = ( rect.Width() + 1 ) * pixelSize;
	int height = rect.Height() + 1;
	uint8_t *d = dst->m_pRaster + pos.y * dst->m_nBytesPerLine + pos.x * pixelSize;
	uint8_t *s = src->m_pRaster + rect.top * src->m_nBytesPerLine + rect.left * pixelSize;

	if( dst == src )
		g_psPixels->move( d, s, dst->m_nBytesPerLine, width, height );
	else
		g_psPixels->copy( d, dst->m_nBytesPerLine, s, src->m_nBytesPerLine, width, height );
}

static inline void blit_convert_copy( SrvBitmap * pcDst, SrvBitmap * pcSrc, const IRect & cSrcRect, const IPoint & cDstPos )
{
	switch ( ( int )pcSrc->m_eColorSpc )
	{
	case CS_CMAP8:
		{
			uint8_t *pSrc = RAS_OFFSET8( pcSrc->m_pRaster, cSrcRect.left, cSrcRect.top, pcSrc->m_nBytesPerLine );

			int nSrcModulo = pcSrc->m_nBytesPerLine - ( cSrcRect.Width() + 1 );

			switch ( ( int )pcDst->m_eColorSpc )
			{
			case CS_CMAP8:
				{
					copy_bitmap( pcDst, pcSrc, cSrcRect, cDstPos, 1 );
					break;
				}
			case CS_RGB16:
				{
					uint16_t *pDst = RAS_OFFSET16( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );

					int nDstModulo = pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 2;

					for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
					{
						for( int x = cSrcRect.left; x <= cSrcRect.right; ++x )
						{
							*pDst++ = COL_TO_RGB16( g_asDefaultPallette[*pSrc++] );
						}
						pSrc += nSrcModulo;
						pDst = ( uint16_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
					}
					break;
				}
			case CS_RGB32:
			case CS_RGBA32:
				{
					uint32_t *pDst = RAS_OFFSET32( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 4;

					for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
					{
						for( int x = cSrcRect.left; x <= cSrcRect.right; ++x )
						{
							*pDst++ = COL_TO_RGB32( g_asDefaultPallette[*pSrc++] );
						}
						pSrc += nSrcModulo;
						pDst = ( uint32_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
					}
					break;
				}
			}
			break;
		}
	case CS_RGB16:
		{
			uint16_t *pSrc = RAS_OFFSET16( pcSrc->m_pRaster, cSrcRect.left, cSrcRect.top, pcSrc->m_nBytesPerLine );

			switch ( ( int )pcDst->m_eColorSpc )
			{
			case CS_RGB16:
				{

					copy_bitmap( pcDst, pcSrc, cSrcRect, cDstPos, 2 );
					break;
				}
			case CS_RGB32:
			case CS_RGBA32:
				{
					uint32_t *pDst = RAS_OFFSET32( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
					int nDstModulo = ( pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 4 ) / 4;
					int nSrcModulo = ( pcSrc->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 2 ) / 2;
					int nWidth = ( cSrcRect.right - cSrcRect.left + 1 );

					for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
					{
						if( g_bUseMMX )
						{
							mmx_rgb16_to_rgb32( ( uint8_t * )pSrc, ( uint8_t * )pDst, cSrcRect.Width() + 1 );
							pSrc += nWidth;
							pDst += nWidth;
						}
						else
						{
							for( int x = cSrcRect.left; x <= cSrcRect.right; ++x )
							{
								*pDst++ = COL_TO_RGB32( RGB16_TO_COL( *pSrc++ ) );
							}
						}
						pSrc += nSrcModulo;
						pDst += nDstModulo;
					}
					if( g_bUseMMX )
						emms();
					break;
				}
			}
			break;
		}
	case CS_RGB32:
	case CS_RGBA32:
		{
			uint32_t *pSrc = RAS_OFFSET32( pcSrc->m_pRaster, cSrcRect.left, cSrcRect.top, pcSrc->m_nBytesPerLine );

			switch ( ( int )pcDst->m_eColorSpc )
			{
			case CS_RGB16:
				{
					uint16_t *pDst = RAS_OFFSET16( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
					int nDstModulo = ( pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 2 ) / 2;
					int nSrcModulo = ( pcSrc->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 4 ) / 4;					
					int nWidth = ( cSrcRect.right - cSrcRect.left + 1 );

					for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
					{
						if( g_bUseMMX )
						{
							mmx_rgb32_to_rgb16( ( uint8_t * )pSrc, ( uint8_t * )pDst, nWidth );
							pSrc += nWidth;
							pDst += nWidth;
						}
						else
						{
							for( int x = cSrcRect.left; x <= cSrcRect.right; ++x )
							{
								*pDst++ = COL_TO_RGB16( RGB32_TO_COL( *pSrc++ ) );
							}
						}
						pSrc += nSrcModulo;
						pDst += nDstModulo;
					}
					if( g_bUseMMX )
						emms();
					break;
				}
			case CS_RGB32:
			case CS_RGBA32:
				{
					copy_bitmap( pcDst, pcSrc, cSrcRect, cDstPos, 4 );
					break;
				}
			}
			break;
		}
	default:
		fprintf( stderr, "blit_convert_copy() unknown src color space %d\n", pcSrc->m_eColorSpc );
		break;
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

static inline void blit_convert_over( SrvBitmap * pcDst, SrvBitmap * pcSrc, const IRect & cSrcRect, const IPoint & cDstPos )
{
	switch ( ( int )pcSrc->m_eColorSpc )
	{
	case CS_CMAP8:
		{
			uint8_t *pSrc = RAS_OFFSET8( pcSrc->m_pRaster, cSrcRect.left, cSrcRect.top, pcSrc->m_nBytesPerLine );

			int nSrcModulo = pcSrc->m_nBytesPerLine - ( cSrcRect.Width() + 1 );

			switch ( ( int )pcDst->m_eColorSpc )
			{
			case CS_RGB16:
				{
					uint16_t *pDst = RAS_OFFSET16( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 2;

					for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
					{
						for( int x = cSrcRect.left; x <= cSrcRect.right; ++x )
						{
							int nPix = *pSrc++;

							if( nPix != TRANSPARENT_CMAP8 )
							{
								*pDst = COL_TO_RGB16( g_asDefaultPallette[nPix] );
							}
							pDst++;
						}
						pSrc += nSrcModulo;
						pDst = ( uint16_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
					}
					break;
				}
			case CS_RGB32:
			case CS_RGBA32:
				{
					uint32_t *pDst = RAS_OFFSET32( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 4;

					for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
					{
						for( int x = cSrcRect.left; x <= cSrcRect.right; ++x )
						{
							int nPix = *pSrc++;

							if( nPix != TRANSPARENT_CMAP8 )
							{
								*pDst = COL_TO_RGB32( g_asDefaultPallette[nPix] );
							}
							pDst++;
						}
						pSrc += nSrcModulo;
						pDst = ( uint32_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
					}
					break;
				}
			default:
				fprintf( stderr, "blit_convert_over() unknown dst colorspace for 8 bit src %d\n", pcDst->m_eColorSpc );
				break;
			}
			break;
		}
	case CS_RGB16:
		{
			uint16_t *pSrc = RAS_OFFSET16( pcSrc->m_pRaster, cSrcRect.left, cSrcRect.top, pcSrc->m_nBytesPerLine );
			int nSrcModulo = pcSrc->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 2;

			switch ( ( int )pcDst->m_eColorSpc )
			{
			case CS_RGB32:
			case CS_RGBA32:
				{
					uint32_t *pDst = RAS_OFFSET32( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 4;

					for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
					{
						for( int x = cSrcRect.left; x <= cSrcRect.right; ++x )
						{
							*pDst++ = COL_TO_RGB32( RGB16_TO_COL( *pSrc++ ) );
						}
						pSrc = ( uint16_t * )( ( ( uint8_t * )pSrc ) + nSrcModulo );
						pDst = ( uint32_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
					}
					break;
				}
			}
			break;
		}
	case CS_RGB32:
	case CS_RGBA32:
		{
			uint32_t *pSrc = RAS_OFFSET32( pcSrc->m_pRaster, cSrcRect.left, cSrcRect.top, pcSrc->m_nBytesPerLine );
			int nSrcModulo = pcSrc->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 4;

			switch ( ( int )pcDst->m_eColorSpc )
			{
			case CS_RGB16:
				{
					uint16_t *pDst = RAS_OFFSET16( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 2;

					for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
					{
						for( int x = cSrcRect.left; x <= cSrcRect.right; ++x )
						{
							uint32_t nPix = *pSrc++;

							if( nPix != 0xffffffff )
							{
								*pDst = COL_TO_RGB16( RGB32_TO_COL( nPix ) );
							}
							pDst++;
						}
						pSrc = ( uint32_t * )( ( ( uint8_t * )pSrc ) + nSrcModulo );
						pDst = ( uint16_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
					}
					break;
				}
			case CS_RGB32:
			case CS_RGBA32:
				{
					uint32_t *pDst = RAS_OFFSET32( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 4;

					for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
					{
						for( int x = cSrcRect.left; x <= cSrcRect.right; ++x )
						{
							uint32_t nPix = *pSrc++;

							if( nPix != 0xffffffff )
							{
								*pDst = nPix;
							}
							pDst++;
						}
						pSrc = ( uint32_t * )( ( ( uint8_t * )pSrc ) + nSrcModulo );
						pDst = ( uint32_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
					}
					break;
				}
			}
			break;
		}
	default:
		fprintf( stderr, "blit_convert_over() unknown src color space %d\n", pcSrc->m_eColorSpc );
		break;
	}
}


//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

static inline void blit_convert_alpha( SrvBitmap * pcDst, SrvBitmap * pcSrc, const IRect & cSrcRect, const IPoint & cDstPos )
{
	uint32_t *pSrc = RAS_OFFSET32( pcSrc->m_pRaster, cSrcRect.left, cSrcRect.top, pcSrc->m_nBytesPerLine );
	int nSrcModulo = pcSrc->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 4;
	bool bNoAlphaChannel = pcDst->m_nFlags & Bitmap::NO_ALPHA_CHANNEL;

	switch ( ( int )pcDst->m_eColorSpc )
	{
	case CS_RGB16:
		{
			uint16_t *pDst = RAS_OFFSET16( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
			int nDstModulo = pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 2;

			nSrcModulo >>= 2;
			nDstModulo >>= 1;

			for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
			{
				for( int x = cSrcRect.left; x <= cSrcRect.right; ++x )
				{
					
					uint32_t nSrcColor = *pSrc++;
					unsigned nAlpha = nSrcColor >> 27;
					
					if( nAlpha == ( 0xff >> 3 ) ) {
						*pDst = ( nSrcColor >> 8 & 0xf800 ) + ( nSrcColor >> 5 & 0x7e0 ) 
								+ ( nSrcColor >> 3  & 0x1f );
					} else if( nAlpha != 0x00 ) {
						uint32_t nDstColor = *pDst;
						nSrcColor = ( ( nSrcColor & 0xfc00 ) << 11 ) + ( nSrcColor >> 8 & 0xf800 )
							      + ( nSrcColor >> 3 & 0x1f );
						nDstColor = ( nDstColor | nDstColor << 16 ) & 0x07e0f81f;
						nDstColor += ( nSrcColor - nDstColor ) * nAlpha >> 5;
						nDstColor &= 0x07e0f81f;
						*pDst = nDstColor | nDstColor >> 16;
					}
					
					pDst++;
				}
				pSrc = pSrc + nSrcModulo;
				pDst = pDst + nDstModulo;
			}
			break;
		}
	case CS_RGB32:
	case CS_RGBA32:
		{
			uint32_t *pDst = RAS_OFFSET32( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
			int nDstModulo = pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 ) * 4;

			/* In-place blits keep the existing forward sampling order. */
			if( g_psPixels == &pixels::sse2 && pcSrc->m_pRaster != pcDst->m_pRaster && cSrcRect.Width() >= 3 )
				return pixels::blitAlphaSSE2( pDst, pcDst->m_nBytesPerLine, pSrc, pcSrc->m_nBytesPerLine,
				                             cSrcRect.Width() + 1, cSrcRect.Height() + 1, bNoAlphaChannel );
			if( g_bUseMMX )
			{
				mmx_blit_alpha32( pDst, pSrc, cSrcRect.Width() + 1, cSrcRect.Height() + 1,
				                  nDstModulo / 4, nSrcModulo / 4, bNoAlphaChannel );
				return;
			}
			else
			{
				nSrcModulo >>= 2;
				nDstModulo >>= 2;

				uint32_t nSrcColor;

				for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
				{
					for( int x = cSrcRect.left; x <= cSrcRect.right; ++x )
					{
						nSrcColor = *pSrc++;
						uint32_t nAlpha = nSrcColor >> 24;
								
						if( nAlpha == 0xff && bNoAlphaChannel )
							*pDst = 0xff000000 | ( nSrcColor & 0x00ffffff );
						else if( nAlpha == 0xff )
							*pDst = ( *pDst & 0xff000000 ) | ( nSrcColor & 0x00ffffff );
						else if( nAlpha != 0x00 )
						{
							uint32_t nDstColor = *pDst;
							uint32_t nSrc1;
							uint32_t nDst1;
							uint32_t nDstAlpha = nDstColor & 0xff000000;

							nSrc1 = nSrcColor & 0xff00ff;
							nDst1 = nDstColor & 0xff00ff;
							nDst1 = ( nDst1 + ( ( nSrc1 - nDst1 ) * nAlpha >> 8 ) ) & 0xff00ff;
							nSrcColor &= 0xff00;
							nDstColor &= 0xff00;
							nDstColor = ( nDstColor + ( ( nSrcColor - nDstColor ) * nAlpha >> 8)) & 0xff00;
							*pDst = nDst1 | nDstColor | nDstAlpha;
						}
						pDst++;
					}
					pSrc = pSrc + nSrcModulo;
					pDst = pDst + nDstModulo;			
				}
			}
			break;
		}
	}
}


//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

/* Dispatch once per clip. The start and step are for the complete image,
 * so drawing disjoint pieces uses exactly the same 16.16 sample positions. */
static inline void blend_scaled( uint16_t &dst, uint32_t src, bool )
{
	const unsigned alpha = src >> 27;
	if( alpha == 31 )
		dst = COL_TO_RGB16( RGB32_TO_COL( src ) );
	else if( alpha )
	{
		uint32_t s = ( ( src & 0xfc00 ) << 11 ) | ( src >> 8 & 0xf800 ) | ( src >> 3 & 31 );
		uint32_t d = ( dst | ( uint32_t )dst << 16 ) & 0x07e0f81f;
		d = ( d + ( ( s - d ) * alpha >> 5 ) ) & 0x07e0f81f;
		dst = d | ( d >> 16 );
	}
}

static inline void blend_scaled( uint32_t &dst, uint32_t src, bool opaque )
{
	const unsigned alpha = src >> 24;
	if( alpha == 255 )
		dst = opaque ? src : ( dst & 0xff000000 ) | ( src & 0xffffff );
	else if( alpha )
	{
		uint32_t rb = dst & 0xff00ff, g = dst & 0xff00;
		rb += ( ( ( src & 0xff00ff ) - rb ) * alpha ) >> 8;
		g += ( ( ( src & 0xff00 ) - g ) * alpha ) >> 8;
		dst = ( dst & 0xff000000 ) | ( rb & 0xff00ff ) | ( g & 0xff00 );
	}
}

template<class D, class S, bool blend = false>
static void stretch( SrvBitmap *out, const SrvBitmap *in, const IRect &source, const BitmapScale &scale, const IRect &clip )
{
	const uint32_t start = ( clip.left - scale.origin.x ) * scale.dx;
	uint32_t y = ( clip.top - scale.origin.y ) * scale.dy;
	const int width = clip.Width() + 1;
	const bool opaque = out->m_nFlags & Bitmap::NO_ALPHA_CHANNEL;
	const bool alias = in->m_pRaster == out->m_pRaster;
	const S *previous = NULL;
	for( int row = clip.top; row <= clip.bottom; ++row, y += scale.dy )
	{
		const S *src = (const S *)( in->m_pRaster + ( source.top + ( y >> 16 ) ) * in->m_nBytesPerLine ) + source.left;
		D *dst = (D *)( out->m_pRaster + row * out->m_nBytesPerLine ) + clip.left;
		if constexpr( !blend )
		{
			/* Reuse completed opaque rows in RAM, including conversions.
			 * Don't read back display memory or change in-place ordering. */
			if( !alias && src == previous && !out->m_bVideoMem && out != g_pcScreenBitmap )
			{
				g_psPixels->copy( (uint8_t *)dst, 0, (uint8_t *)dst - out->m_nBytesPerLine, 0, width * sizeof( D ), 1 );
				continue;
			}
			previous = src;
		}
		uint32_t x = start;
		if constexpr( sizeof( D ) == sizeof( S ) )
		{
			if( alias )
			{
				/* Keep the current sample across repeated writes, even
				 * if they cover its source pixel. */
				int i = 0;
				while( i < width )
				{
					uint32_t index = x >> 16;
					S sample = src[index];
					do
					{
						if constexpr( blend )
							blend_scaled( dst[i], sample, opaque );
						else
							dst[i] = sample;
						++i;
						x += scale.dx;
					} while( i < width && ( x >> 16 ) == index );
				}
				continue;
			}
		}
		if constexpr( !blend && sizeof( S ) == sizeof( D ) )
			pixels::scaleRow( *g_psPixels, dst, src, width, x, scale.dx );
		else
		{
			/* SSE2 lacks indexed loads. Keep these samples scalar. */
			#pragma GCC novector
			for( int i = 0; i < width; ++i, x += scale.dx )
			{
				S sample = src[x >> 16];
				if constexpr( blend )
					blend_scaled( dst[i], sample, opaque );
				else if constexpr( sizeof( D ) == 2 )
					dst[i] = COL_TO_RGB16( RGB32_TO_COL( sample ) );
				else
					dst[i] = COL_TO_RGB32( RGB16_TO_COL( sample ) );
			}
		}
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

bool DisplayDriver::BltBitmap( SrvBitmap * dstbm, SrvBitmap * srcbm, IRect cSrcRect, IRect cDstRect, int nMode, int nAlpha )
{
	LockBitmap( dstbm, srcbm, cSrcRect, cDstRect );
	switch ( nMode )
	{
	case DM_COPY:
		blit_convert_copy( dstbm, srcbm, cSrcRect, cDstRect.LeftTop() );
		break;
	case DM_OVER:
		blit_convert_over( dstbm, srcbm, cSrcRect, cDstRect.LeftTop() );
		break;
	case DM_BLEND:
		if( srcbm->m_eColorSpc == CS_RGB32 || srcbm->m_eColorSpc == CS_RGBA32 )
		{
			blit_convert_alpha( dstbm, srcbm, cSrcRect, cDstRect.LeftTop() );
		}
		else if( srcbm->m_eColorSpc == CS_CMAP8 )
		{
			blit_convert_over( dstbm, srcbm, cSrcRect, cDstRect.LeftTop() );
		} 
		else 
		{
			blit_convert_copy( dstbm, srcbm, cSrcRect, cDstRect.LeftTop() );
		}
		break;
	}
	UnlockBitmap( dstbm, srcbm, cSrcRect, cDstRect );
	return ( true );
}

/* Keep the driver's bitmap synchronization around each visible fragment. */
void DisplayDriver::StretchBitmap( SrvBitmap *dst, SrvBitmap *src, const IRect &source, const BitmapScale &scale, const IRect &clip, int mode )
{
	const bool dst16 = dst->m_eColorSpc == CS_RGB16;
	if( !dst16 && dst->m_eColorSpc != CS_RGB32 && dst->m_eColorSpc != CS_RGBA32 )
		return;
	LockBitmap( dst, src, source, clip );
	if( src->m_eColorSpc == CS_RGB16 )
	{
		if( dst16 )
			stretch<uint16_t, uint16_t>( dst, src, source, scale, clip );
		else
			stretch<uint32_t, uint16_t>( dst, src, source, scale, clip );
	}
	else if( src->m_eColorSpc == CS_RGB32 || src->m_eColorSpc == CS_RGBA32 )
	{
		if( mode == DM_BLEND )
		{
			if( dst16 )
				stretch<uint16_t, uint32_t, true>( dst, src, source, scale, clip );
			else
				stretch<uint32_t, uint32_t, true>( dst, src, source, scale, clip );
		}
		else if( dst16 )
			stretch<uint16_t, uint32_t>( dst, src, source, scale, clip );
		else
			stretch<uint32_t, uint32_t>( dst, src, source, scale, clip );
	}
	UnlockBitmap( dst, src, source, clip );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void DisplayDriver::RenderGlyph( SrvBitmap * pcBitmap, Glyph * pcGlyph, const IPoint & cPos, const IRect & cClipRect, const Color32_s & sFgColor )
{
	IRect cBounds = pcGlyph->m_cBounds + cPos;
	IRect cRect = cBounds & cClipRect;
	bool bNoAlphaChannel = pcBitmap->m_nFlags & Bitmap::NO_ALPHA_CHANNEL;
	
	if( cRect.IsValid() == false )
	{
		return;
	}
	int sx = cRect.left - cBounds.left;
	int sy = cRect.top - cBounds.top;

	int nWidth = cRect.Width() + 1;
	int nHeight = cRect.Height() + 1;

	int nSrcModulo = pcGlyph->m_nBytesPerLine - nWidth;
	
	LockBitmap( pcBitmap, NULL, IRect(), cRect );

	uint8_t *pSrc = pcGlyph->m_pRaster + sx + sy * pcGlyph->m_nBytesPerLine;

	Color32_s sCurCol;
	Color32_s sBgColor;

	if( pcBitmap->m_eColorSpc == CS_RGB16 )
	{
		int nDstModulo = pcBitmap->m_nBytesPerLine / 2 - nWidth;
		uint16_t *pDst = ( uint16_t * )pcBitmap->m_pRaster + cRect.left + cRect.top * pcBitmap->m_nBytesPerLine / 2;

		uint32_t nFgColor = COL_TO_RGB16( sFgColor );
	
		for( int y = 0; y < nHeight; ++y )
		{
			for( int x = 0; x < nWidth; ++x )
			{
				int nAlpha = *pSrc++;
			
				if( nAlpha > 0 )
				{
					if( nAlpha == NUM_FONT_GRAYS - 1 )
					{
						*pDst = nFgColor;
					}
					else
					{
						nAlpha >>= 3;
						
						uint32_t nDstColor = *pDst;
						uint32_t nSrcColor = ( nFgColor | nFgColor << 16 ) & 0x07e0f81f;
						nDstColor = ( nDstColor | nDstColor << 16 ) & 0x07e0f81f;
						nDstColor += ( nSrcColor - nDstColor ) * nAlpha >> 5;
						nDstColor &= 0x07e0f81f;
						*pDst = nDstColor | nDstColor >> 16;
					}
				}
				pDst++;
			}
			pSrc += nSrcModulo;
			pDst += nDstModulo;
		}
	}
	else if( pcBitmap->m_eColorSpc == CS_RGB32 || pcBitmap->m_eColorSpc == CS_RGBA32 )
	{
		int nDstModulo = pcBitmap->m_nBytesPerLine / 4 - nWidth;
		uint32_t *pDst = ( uint32_t * )pcBitmap->m_pRaster + cRect.left + cRect.top * pcBitmap->m_nBytesPerLine / 4;

		uint32_t nFgColor = COL_TO_RGB32( sFgColor );
		
		if( g_psPixels == &pixels::sse2 && nWidth >= 4 )
		{
			pixels::glyphSSE2( pDst, pcBitmap->m_nBytesPerLine, pSrc, pcGlyph->m_nBytesPerLine,
			                   nWidth, nHeight, nFgColor, bNoAlphaChannel );
			UnlockBitmap( pcBitmap, NULL, IRect(), cRect );
			return;
		}
		if( g_bUseMMX )
		{
			mmx_render_glyph_over32( pDst, pSrc, nWidth, nHeight, nFgColor, nDstModulo, nSrcModulo,
									bNoAlphaChannel );
			UnlockBitmap( pcBitmap, NULL, IRect(), cRect );
			return;
		}
		

		for( int y = 0; y < nHeight; ++y )
		{
			for( int x = 0; x < nWidth; ++x )
			{
				uint32_t nAlpha = *pSrc++;

				if( nAlpha > 0 )
				{
					if( nAlpha == NUM_FONT_GRAYS - 1 )
					{
						if( bNoAlphaChannel )
							*pDst = 0xff000000 | ( nFgColor & 0x00ffffff );
						else {
							uint32_t nDstAlpha = *pDst & 0xff000000;
							*pDst = nDstAlpha | ( nFgColor & 0x00ffffff );
						}
					}
					else
					{
						uint32_t nDstColor = *pDst;
						uint32_t nDstAlpha = nDstColor & 0xff000000;
						uint32_t nSrcColor = nFgColor;
						uint32_t nSrc1 = nSrcColor & 0xff00ff;
						uint32_t nDst1 = nDstColor & 0xff00ff;
						
						nDst1 = ( nDst1 + ( ( nSrc1 - nDst1 ) * nAlpha >> 8 ) ) & 0xff00ff;
						nSrcColor &= 0xff00;
						nDstColor &= 0xff00;
						nDstColor = ( nDstColor + ( ( nSrcColor - nDstColor ) * nAlpha >> 8 ) ) & 0xff00;
						*pDst = nDst1 | nDstColor | nDstAlpha;
					}
				}
				pDst++;
			}
			pSrc += nSrcModulo;
			pDst += nDstModulo;
		}
	}
	UnlockBitmap( pcBitmap, NULL, IRect(), cRect );
}

void DisplayDriver::RenderGlyphBlend( SrvBitmap * pcBitmap, Glyph * pcGlyph, const IPoint & cPos, const IRect & cClipRect, const Color32_s & sFgColor )
{
	IRect cBounds = pcGlyph->m_cBounds + cPos;
	IRect cRect = cBounds & cClipRect;

	if( cRect.IsValid() == false )
	{
		return;
	}
	int sx = cRect.left - cBounds.left;
	int sy = cRect.top - cBounds.top;

	int nWidth = cRect.Width() + 1;
	int nHeight = cRect.Height() + 1;

	int nSrcModulo = pcGlyph->m_nBytesPerLine - nWidth;
	
	LockBitmap( pcBitmap, NULL, IRect(), cRect );

	uint8_t *pSrc = pcGlyph->m_pRaster + sx + sy * pcGlyph->m_nBytesPerLine;

	int nDstModulo = pcBitmap->m_nBytesPerLine / 4 - nWidth;
	uint32_t *pDst = ( uint32_t * )pcBitmap->m_pRaster + cRect.left + cRect.top * pcBitmap->m_nBytesPerLine / 4;

	/* DM_BLEND text writes a mask, including zero coverage. */
	const uint32_t rgb = COL_TO_RGB32( sFgColor ) & 0xffffff;
	for( int y = 0; y < nHeight; ++y )
	{
		if( sFgColor.alpha == 255 )
		{
			for( int x = 0; x < nWidth; ++x )
				*pDst++ = rgb | ( (uint32_t)*pSrc++ << 24 );
		}
		else
		{
			for( int x = 0; x < nWidth; ++x )
				*pDst++ = rgb | ( ( sFgColor.alpha * (uint32_t)*pSrc++ / 255 ) << 24 );
		}
		pSrc += nSrcModulo;
		pDst += nDstModulo;
	}
	UnlockBitmap( pcBitmap, NULL, IRect(), cRect );
}

void DisplayDriver::RenderGlyph( SrvBitmap * pcBitmap, Glyph * pcGlyph, const IPoint & cPos, const IRect & cClipRect, const uint32_t *anPallette )
{
	IRect cBounds = pcGlyph->m_cBounds + cPos;
	IRect cRect = cBounds & cClipRect;

	if( cRect.IsValid() == false )
	{
		return;
	}
	int sx = cRect.left - cBounds.left;
	int sy = cRect.top - cBounds.top;

	int nWidth = cRect.Width() + 1;
	int nHeight = cRect.Height() + 1;

	int nSrcModulo = pcGlyph->m_nBytesPerLine - nWidth;
	
	LockBitmap( pcBitmap, NULL, IRect(), cRect );

	uint8_t *pSrc = pcGlyph->m_pRaster + sx + sy * pcGlyph->m_nBytesPerLine;

	if( pcBitmap->m_eColorSpc == CS_RGB16 )
	{
		int nDstModulo = pcBitmap->m_nBytesPerLine / 2 - nWidth;
		uint16_t *pDst = ( uint16_t * )pcBitmap->m_pRaster + cRect.left + cRect.top * pcBitmap->m_nBytesPerLine / 2;
		bool bAddLast = false;
		if( nWidth & 1 )
		{
			bAddLast = true;
			nWidth -= 1;
		}

		for( int y = 0; y < nHeight; ++y )
		{
			
			for( int x = 0; x < nWidth / 2; ++x )
			{
				int nAlpha1 = *pSrc++;
				int nAlpha2 = *pSrc++;
				
				if( nAlpha1 > 0 && nAlpha2 > 0 )
				{
					uint32_t* pDstConvert = (uint32_t*)pDst;
					*pDstConvert = anPallette[nAlpha2] << 16 | anPallette[nAlpha1];
					pDst += 2;
				} else 
				{
					if( nAlpha1 > 0 )
						*pDst = anPallette[nAlpha1];
					pDst++;
					if( nAlpha2 > 0 )
						*pDst = anPallette[nAlpha2];
					pDst++;
				}	
			}
			if( bAddLast )
			{
				int nAlpha = *pSrc++;

				if( nAlpha > 0 )
					*pDst = anPallette[nAlpha];
				pDst++;
			}
			pSrc += nSrcModulo;
			pDst += nDstModulo;
		}
	}
	else if( pcBitmap->m_eColorSpc == CS_RGB32 || pcBitmap->m_eColorSpc == CS_RGBA32 )
	{
		int nDstModulo = pcBitmap->m_nBytesPerLine / 4 - nWidth;
		uint32_t *pDst = ( uint32_t * )pcBitmap->m_pRaster + cRect.left + cRect.top * pcBitmap->m_nBytesPerLine / 4;

		for( int y = 0; y < nHeight; ++y )
		{
			int x = 0;
			for( ; x + 4 <= nWidth; x += 4 )
			{
				uint32_t group;
				memcpy( &group, pSrc + x, 4 );
				if( !group )
					continue;
				for( int i = x; i < x + 4; ++i )
					if( pSrc[i] )
						pDst[i] = anPallette[pSrc[i]];
			}
			for( ; x < nWidth; ++x )
				if( pSrc[x] )
					pDst[x] = anPallette[pSrc[x]];
			pSrc += nWidth;
			pDst += nWidth;
			pSrc += nSrcModulo;
			pDst += nDstModulo;
		}
	}
	UnlockBitmap( pcBitmap, NULL, IRect(), cRect );
	return;
}

/** Create a new Video overlay.
 * \par Description:
 * Should create a new video overlay.
 * \par
 * \param cSize - Size of the source.
 * \param cDst - Destination position and size.
 * \param eFormat - Format of the overlay.
 * \param phArea - Pointer to the area of the overlay.
 * \return
 * true if the call was successful
 * \sa
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/

bool DisplayDriver::CreateVideoOverlay( const os::IPoint & cSize, const os::IRect & cDst, os::color_space eFormat, os::Color32_s sColorKey, area_id *phArea )
{
	return ( false );
}

/** Recreate a Video overlay.
 * \par Description:
 * Should recreate a video overlay.
 * \par
 * \param cSize - Size of the source.
 * \param cDst - Destination position and size.
 * \param eFormat - Format of the overlay.
 * \param phArea - Pointer to the area of the overlay.
 * \return
 * true if the call was successful
 * \sa
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/

bool DisplayDriver::RecreateVideoOverlay( const os::IPoint & cSize, const os::IRect & cDst, os::color_space eFormat, area_id *phArea )
{
	return ( false );
}

/** Delete a created Video overlay.
 * \par Description:
 * Should delete a video overlay.
 * \par
 * \param phArea - Pointer to the area of the overlay.
 * \sa
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/

void DisplayDriver::DeleteVideoOverlay( area_id *phArea )
{
}

/** Control call.
 * \par Description:
 * Control calls work like the ioctl function for kernel drivers. They can be used
 * to implement features which are not convered by the display driver api.
 * \par
 * \param nCommand - Command;
 * \param pData - Pointer to the data block.
 * \param nDataSize - Size of the data block.
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
status_t DisplayDriver::Control( int nCommand, void* pData, size_t nDataSize )
{
	return( -ENOENT );
}

void DisplayDriver::__VW_reserved1__()
{
}
void DisplayDriver::__VW_reserved2__()
{
}
void DisplayDriver::__VW_reserved3__()
{
}
void DisplayDriver::__VW_reserved4__()
{
}
void DisplayDriver::__VW_reserved5__()
{
}
void DisplayDriver::__VW_reserved6__()
{
}
void DisplayDriver::__VW_reserved7__()
{
}
void DisplayDriver::__VW_reserved8__()
{
}
void DisplayDriver::__VW_reserved9__()
{
}



















