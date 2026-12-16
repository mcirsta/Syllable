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
#include <sys/mman.h>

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

	/* Get system information and check if we have MMX support */
	system_info sSysInfo;

	if( get_system_info( &sSysInfo ) == 0 && sSysInfo.nCPUType & CPU_FEATURE_MMX )
		g_bUseMMX = true;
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
	if( g_bUseMMX )
	{
		mmx_fill32( pDst, nMod, W, H, nColor );
		emms();
		return;
	}
	
	int X, Y;
	for( Y = 0; Y < H; ++Y )
	{
		for( X = 0; X < W; ++X )
		{
			*pDst++ = nColor;
		}
		pDst += nMod;
	}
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
	if( g_bUseMMX )
	{
		mmx_fill_alpha32( pDst, nMod, W, H, nColor, nFlags );
		emms();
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

static inline void Blit( uint8_t *Src, uint8_t *Dst, int SMod, int DMod, int W, int H, bool Rev )
{
	int i;
	int X, Y;
	uint32_t *LSrc;
	uint32_t *LDst;

	if( Rev )
	{
		if( g_bUseMMX )
		{
			Src -= W - 1;
			Dst -= W - 1;
			DMod += W;
			SMod += W;
			for( Y = 0; Y < H; ++Y )
			{
				mmx_revcpy( Dst, Src, W );
				Dst -= DMod;
				Src -= SMod;
			}
			return;
		}

		for( Y = 0; Y < H; Y++ )
		{
			for( X = 0; ( X < W ) && ( ( uint32_t ( Src - 7 ) )&7 ); X++ )
			{
				*Dst-- = *Src--;
			}

			LSrc = ( uint32_t * )( ( ( uint32_t )Src ) - 7 );
			LDst = ( uint32_t * )( ( ( uint32_t )Dst ) - 7 );

			
			i = ( W - X ) / 4;
			X += i * 4;
			for( ; i; i-- )
			{
				*LDst-- = *LSrc--;
			}

			Src = ( uint8_t * )( ( ( uint32_t )LSrc ) + 7 );
			Dst = ( uint8_t * )( ( ( uint32_t )LDst ) + 7 );

			for( ; X < W; X++ )
			{
				*Dst-- = *Src--;
			}

			Dst -= ( int32_t )DMod;
			Src -= ( int32_t )SMod;
		}
	}
	else
	{
		if( g_bUseMMX )
		{
			DMod += W;
			SMod += W;
			for( Y = 0; Y < H; ++Y )
			{
				mmx_memcpy( Dst, Src, W );
				Dst += DMod;
				Src += SMod;
			}
			return;
		}
		
		for( Y = 0; Y < H; Y++ )
		{
			for( X = 0; ( X < W ) && ( ( ( uint32_t )Src ) & 7 ); ++X )
			{
				*Dst++ = *Src++;
			}

			LSrc = ( uint32_t * )Src;
			LDst = ( uint32_t * )Dst;
			
			i = ( W - X ) / 4;
			X += i * 4;

			for( ; i; i-- )
			{
				*LDst++ = *LSrc++;
			}

			Src = ( uint8_t * )LSrc;
			Dst = ( uint8_t * )LDst;

			for( ; X < W; X++ )
			{
				*Dst++ = *Src++;
			}

			Dst += DMod;
			Src += SMod;
		}
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

static inline void BitBlit( SrvBitmap * sbm, SrvBitmap * dbm, int sx, int sy, int dx, int dy, int w, int h )
{
	int Smod, Dmod;
	int BytesPerPix = 1;

	int InPtr, OutPtr;

	int nBitsPerPix = BitsPerPixel( dbm->m_eColorSpc );

	BytesPerPix = nBitsPerPix / 8;
	
	sx *= BytesPerPix;
	dx *= BytesPerPix;
	w *= BytesPerPix;

	if( sx >= dx )
	{
		if( sy >= dy )
		{
			Smod = sbm->m_nBytesPerLine - w;
			Dmod = dbm->m_nBytesPerLine - w;
			InPtr = sy * sbm->m_nBytesPerLine + sx;
			OutPtr = dy * dbm->m_nBytesPerLine + dx;

			Blit( sbm->m_pRaster + InPtr, dbm->m_pRaster + OutPtr, Smod, Dmod, w, h, false );
		}
		else
		{
			Smod = -sbm->m_nBytesPerLine - w;
			Dmod = -dbm->m_nBytesPerLine - w;
			InPtr = ( ( sy + h - 1 ) * sbm->m_nBytesPerLine ) + sx;
			OutPtr = ( ( dy + h - 1 ) * dbm->m_nBytesPerLine ) + dx;

			Blit( sbm->m_pRaster + InPtr, dbm->m_pRaster + OutPtr, Smod, Dmod, w, h, false );
		}
	}
	else
	{
		if( sy > dy )
		{
			Smod = -( sbm->m_nBytesPerLine + w );
			Dmod = -( dbm->m_nBytesPerLine + w );
			InPtr = ( sy * sbm->m_nBytesPerLine ) + sx + w - 1;
			OutPtr = ( dy * dbm->m_nBytesPerLine ) + dx + w - 1;
			Blit( sbm->m_pRaster + InPtr, dbm->m_pRaster + OutPtr, Smod, Dmod, w, h, true );
		}
		else
		{
			Smod = sbm->m_nBytesPerLine - w;
			Dmod = dbm->m_nBytesPerLine - w;
			InPtr = ( sy + h - 1 ) * sbm->m_nBytesPerLine + sx + w - 1;
			OutPtr = ( dy + h - 1 ) * dbm->m_nBytesPerLine + dx + w - 1;
			Blit( sbm->m_pRaster + InPtr, dbm->m_pRaster + OutPtr, Smod, Dmod, w, h, true );
		}
	}
	if( g_bUseMMX )
		emms();
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------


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
					if( pcSrc == pcDst )
					{
						BitBlit( pcSrc, pcDst, cSrcRect.left, cSrcRect.top, cDstPos.x, cDstPos.y, cSrcRect.Width() + 1, cSrcRect.Height(  ) + 1 );
						break;
					}

					uint8_t *pDst = RAS_OFFSET8( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine - ( cSrcRect.Width() + 1 );

					for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
					{
						if( g_bUseMMX )
							mmx_memcpy( ( uint8_t * )pDst, ( uint8_t * )pSrc, ( cSrcRect.right - cSrcRect.left + 1 ) );
						else
							memcpy( ( uint8_t * )pDst, ( uint8_t * )pSrc, ( cSrcRect.right - cSrcRect.left + 1 ) );
						pSrc += ( cSrcRect.right - cSrcRect.left + 1 );
						pDst += ( cSrcRect.right - cSrcRect.left + 1 );
						pSrc = ( uint8_t * )( ( ( uint8_t * )pSrc ) + nSrcModulo );
						pDst = ( uint8_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
					}
					if( g_bUseMMX )
						emms();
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

					if( pcSrc == pcDst )
					{
						BitBlit( pcSrc, pcDst, cSrcRect.left, cSrcRect.top, cDstPos.x, cDstPos.y, cSrcRect.Width() + 1, cSrcRect.Height(  ) + 1 );
						break;
					}

					uint16_t *pDst = RAS_OFFSET16( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
		
					int nDstModulo = pcDst->m_nBytesPerLine / 2;
					int nSrcModulo = pcSrc->m_nBytesPerLine / 2;			
					int nWidth = 2 * ( cSrcRect.right - cSrcRect.left + 1 );

					if( g_bUseMMX )
					{
						for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
						{
							mmx_memcpy( ( uint8_t * )pDst, ( uint8_t * )pSrc, nWidth );
							pSrc += nSrcModulo;
							pDst += nDstModulo;
						
						}
						emms();
					}				
					else
					{
						for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y )
						{
							memcpy( ( uint8_t * )pDst, ( uint8_t * )pSrc, nWidth );
							pSrc += nSrcModulo;
							pDst += nDstModulo;
						
						}
					}				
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
					if( pcSrc == pcDst )
					{
						BitBlit( pcSrc, pcDst, cSrcRect.left, cSrcRect.top, cDstPos.x, cDstPos.y, cSrcRect.Width() + 1, cSrcRect.Height(  ) + 1 );
						break;
					}
					uint32_t *pDst = RAS_OFFSET32( pcDst->m_pRaster, cDstPos.x, cDstPos.y, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine / 4;
					int nSrcModulo = pcSrc->m_nBytesPerLine / 4;					
					int nWidth = 4 * ( cSrcRect.right - cSrcRect.left + 1 );

					if( g_bUseMMX )
					{
						for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y ) {
							mmx_memcpy( ( uint8_t * )pDst, ( uint8_t * )pSrc, nWidth );							
							pSrc += nSrcModulo;
							pDst += nDstModulo;
						}
						emms();
					}
					else
					{
						for( int y = cSrcRect.top; y <= cSrcRect.bottom; ++y ) {
							memcpy( ( uint8_t * )pDst, ( uint8_t * )pSrc, nWidth );
							pSrc += nSrcModulo;
							pDst += nDstModulo;
						}					
					}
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

			if( g_bUseMMX )
			{
				mmx_blit_alpha32( pcDst, pcSrc, cSrcRect, cDstPos );
				emms();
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

/* A stretched copy within one colour space can copy its rows with machine
   code made for the blit: a load (lods) for the first source pixel and for
   each step to the next one, and a store (stos) for each destination pixel,
   in the order of the C loops below. One blit at a time has the code, under
   g_cCopyRowLock; it lives in an executable mapping made at the first such
   blit. A row whose code would not fit takes the C loop. The code needs no
   MMX, but it runs only where MMX was found, as it always has. */
static const int COPY_ROW_CODE_SIZE = 16384;
static uint8_t *g_pCopyRowCode = NULL;
static Locker g_cCopyRowLock( "copy_row_lock" );

/* lods (0xAD) or stos (0xAB) of nPixelSize bytes: the prefix 0x66 makes them move 16 bits. */
static inline uint8_t *put_string_op( uint8_t *pCode, uint8_t nOpcode, int nPixelSize )
{
	if( nPixelSize == 2 )
		*pCode++ = 0x66;
	*pCode++ = nOpcode;
	return ( pCode );
}

/* Takes g_cCopyRowLock and makes the row code for pixels of nPixelSize
   bytes (2 or 4), which begin nCurrentX (of 65536) into the first source
   pixel. Returns false, without the lock, when the code would not fit or
   there is no memory for it. */
static bool begin_copy_row( int nPixelSize, int nDstWidth, uint32_t nCurrentX, uint32_t nStepX )
{
	/* At most nSrcWidth loads, nDstWidth stores and a ret. */
	const int nOpSize = ( nPixelSize == 2 ) ? 2 : 1;
	const int nSrcWidth = ( ( nCurrentX + ( nDstWidth - 1 ) * nStepX ) >> 16 ) + 1;

	if( ( nSrcWidth + nDstWidth ) * nOpSize + 1 > COPY_ROW_CODE_SIZE )
		return ( false );

	g_cCopyRowLock.Lock();
	if( g_pCopyRowCode == NULL )
	{
		void *pMap = mmap( NULL, COPY_ROW_CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );

		if( pMap == MAP_FAILED )
		{
			g_cCopyRowLock.Unlock();
			return ( false );
		}
		g_pCopyRowCode = ( uint8_t * )pMap;
	}

	uint8_t *pCode = put_string_op( g_pCopyRowCode, 0xAD, nPixelSize );

	for( int x = 0; x < nDstWidth; ++x )
	{
		while( nCurrentX >= 0x10000 ) {
			pCode = put_string_op( pCode, 0xAD, nPixelSize );
			nCurrentX -= 0x10000;
		}
		pCode = put_string_op( pCode, 0xAB, nPixelSize );
		nCurrentX += nStepX;
	}
	*pCode++ = 0xC3;	// ret
	return ( true );
}

/* Copies a row with the code begin_copy_row() made. It loads through ESI
   and stores through EDI, and holds the pixel in AX or EAX. */
static inline void copy_row( void *pDst, const void *pSrc )
{
	uint32_t nPixel;

	__asm__ __volatile__ ( "call *%3" : "+D" ( pDst ), "+S" ( pSrc ), "=&a" ( nPixel ) : "r" ( g_pCopyRowCode ) : "memory" );
}

static inline void end_copy_row()
{
	g_cCopyRowLock.Unlock();
}

/* The stretched blits draw the part cClip, which lies in cDstRect, of what
   cSrcRect gives when it is drawn over all of cDstRect: each pixel is the
   same whatever part is drawn. */
static inline void blit_convert_stretch_copy( SrvBitmap * pcDst, SrvBitmap * pcSrc, const IRect & cSrcRect, const IRect & cDstRect, const IRect & cClip )
{
	uint32_t nStepX = ( ( uint32_t )( cSrcRect.Width() + 1 ) << 16 ) / ( cDstRect.Width() + 1 );
	uint32_t nStepY = ( ( uint32_t )( cSrcRect.Height() + 1 ) << 16 ) / ( cDstRect.Height() + 1 );
	uint32_t nStartX = ( cClip.left - cDstRect.left ) * nStepX;
	uint32_t nStartY = ( cClip.top - cDstRect.top ) * nStepY;
	int nSrcX = cSrcRect.left + ( nStartX >> 16 );
	uint32_t nCurrentX = 0;
	uint32_t nCurrentY = nStartY & 0xffff;
	uint32_t nSrcY = cSrcRect.top + ( nStartY >> 16 );
			
	switch ( ( int )pcSrc->m_eColorSpc )
	{
	case CS_RGB16:
		{
			switch ( ( int )pcDst->m_eColorSpc )
			{
			case CS_RGB16:
				{
					uint16_t *pDst = RAS_OFFSET16( pcDst->m_pRaster, cClip.left, cClip.top, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine - ( cClip.Width() + 1 ) * 2;
										
					bool bRowCode = g_bUseMMX && begin_copy_row( 2, cClip.Width() + 1, nStartX & 0xffff, nStepX );
					
					for( int y = cClip.top; y <= cClip.bottom; ++y )
					{
						nCurrentX = nStartX & 0xffff;
						uint16_t *pSrc = RAS_OFFSET16( pcSrc->m_pRaster, nSrcX, nSrcY, pcSrc->m_nBytesPerLine );
						uint16_t nDst = *pSrc;
						if( bRowCode )
						{
							copy_row( pDst, pSrc );
							pDst += cClip.Width() + 1;
						}
						else
						{
							for( int x = cClip.left; x <= cClip.right; ++x )
							{
								while( nCurrentX >= 0x10000 ) {
									pSrc++;
									nDst = *pSrc;
									nCurrentX -= 0x10000;
								}
								*pDst++ = nDst;
								nCurrentX += nStepX;
							}
						}
						pDst = ( uint16_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
						nCurrentY += nStepY;	
						while( nCurrentY >= 0x10000 ) {
							nSrcY++;
							nCurrentY -= 0x10000;
						}
					}
					if( bRowCode )
						end_copy_row();
					break;
				}
			case CS_RGB32:
			case CS_RGBA32:
				{
					uint32_t *pDst = RAS_OFFSET32( pcDst->m_pRaster, cClip.left, cClip.top, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine - ( cClip.Width() + 1 ) * 4;

					for( int y = cClip.top; y <= cClip.bottom; ++y )
					{
						uint16_t *pSrc = RAS_OFFSET16( pcSrc->m_pRaster, nSrcX, nSrcY, pcSrc->m_nBytesPerLine );
						uint32_t nDst = COL_TO_RGB32( RGB16_TO_COL( *pSrc ) );
						nCurrentX = nStartX & 0xffff;
						for( int x = cClip.left; x <= cClip.right; ++x )
						{
							while( nCurrentX >= 0x10000 ) {
								pSrc++;
								nDst = COL_TO_RGB32( RGB16_TO_COL( *pSrc ) );
								nCurrentX -= 0x10000;
							}
							*pDst++ = nDst;
							nCurrentX += nStepX;
						}
						pDst = ( uint32_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
						nCurrentY += nStepY;	
						while( nCurrentY >= 0x10000 ) {
							nSrcY++;
							nCurrentY -= 0x10000;
						}
					}
					break;
				}
			}
			break;
		}
	case CS_RGB32:
	case CS_RGBA32:
		{
			switch ( ( int )pcDst->m_eColorSpc )
			{
			case CS_RGB16:
				{
					uint16_t *pDst = RAS_OFFSET16( pcDst->m_pRaster, cClip.left, cClip.top, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine - ( cClip.Width() + 1 ) * 2;

					for( int y = cClip.top; y <= cClip.bottom; ++y )
					{
						nCurrentX = nStartX & 0xffff;
						uint32_t *pSrc = RAS_OFFSET32( pcSrc->m_pRaster, nSrcX, nSrcY, pcSrc->m_nBytesPerLine );
						uint32_t nSrc = *pSrc;
						uint16_t nDst = ( nSrc >> 8 & 0xf800 ) + ( nSrc >> 5 & 0x7e0 ) + ( nSrc >> 3  & 0x1f );
						for( int x = cClip.left; x <= cClip.right; ++x )
						{
							while( nCurrentX >= 0x10000 ) {
								pSrc++;
								uint32_t nSrc = *pSrc; 
								nDst = ( nSrc >> 8 & 0xf800 ) + ( nSrc >> 5 & 0x7e0 ) + ( nSrc >> 3  & 0x1f );
								nCurrentX -= 0x10000;
							}
							*pDst++ = nDst;
							nCurrentX += nStepX;
						}
						pDst = ( uint16_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
						nCurrentY += nStepY;	
						while( nCurrentY >= 0x10000 ) {
							nSrcY++;
							nCurrentY -= 0x10000;
						}
					}
					break;
				}
			case CS_RGB32:
			case CS_RGBA32:
				{
					uint32_t *pDst = RAS_OFFSET32( pcDst->m_pRaster, cClip.left, cClip.top, pcDst->m_nBytesPerLine );
					int nDstModulo = pcDst->m_nBytesPerLine - ( cClip.Width() + 1 ) * 4;
										
					bool bRowCode = g_bUseMMX && begin_copy_row( 4, cClip.Width() + 1, nStartX & 0xffff, nStepX );
					
					for( int y = cClip.top; y <= cClip.bottom; ++y )
					{
						nCurrentX = nStartX & 0xffff;
						uint32_t *pSrc = RAS_OFFSET32( pcSrc->m_pRaster, nSrcX, nSrcY, pcSrc->m_nBytesPerLine );
						uint32_t nDst = *pSrc;
						if( bRowCode )
						{
							copy_row( pDst, pSrc );
							pDst += cClip.Width() + 1;
						}
						else
						{
							for( int x = cClip.left; x <= cClip.right; ++x )
							{
								while( nCurrentX >= 0x10000 ) {
									pSrc++;
									nDst = *pSrc;
									nCurrentX -= 0x10000;
								}
								*pDst++ = nDst;
								nCurrentX += nStepX;
							}
						}
						pDst = ( uint32_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
						nCurrentY += nStepY;	
						while( nCurrentY >= 0x10000 ) {
							nSrcY++;
							nCurrentY -= 0x10000;
						}
					}
					if( bRowCode )
						end_copy_row();
					break;
				}
			}
			break;
		}
	default:
		fprintf( stderr, "blit_convert_stretch_copy() unknown src color space %d\n", pcSrc->m_eColorSpc );
		break;
	}
}

static inline void blit_convert_stretch_alpha( SrvBitmap * pcDst, SrvBitmap * pcSrc, const IRect & cSrcRect, const IRect & cDstRect, const IRect & cClip )
{
	uint32_t nStepX = ( ( uint32_t )( cSrcRect.Width() + 1 ) << 16 ) / ( cDstRect.Width() + 1 );
	uint32_t nStepY = ( ( uint32_t )( cSrcRect.Height() + 1 ) << 16 ) / ( cDstRect.Height() + 1 );
	uint32_t nStartX = ( cClip.left - cDstRect.left ) * nStepX;
	uint32_t nStartY = ( cClip.top - cDstRect.top ) * nStepY;
	int nSrcX = cSrcRect.left + ( nStartX >> 16 );
	uint32_t nCurrentX = 0;
	uint32_t nCurrentY = nStartY & 0xffff;
	uint32_t nSrcY = cSrcRect.top + ( nStartY >> 16 );
			
	switch ( ( int )pcDst->m_eColorSpc )
	{
		case CS_RGB16:
		{
			uint16_t *pDst = RAS_OFFSET16( pcDst->m_pRaster, cClip.left, cClip.top, pcDst->m_nBytesPerLine );
			int nDstModulo = pcDst->m_nBytesPerLine - ( cClip.Width() + 1 ) * 2;

			for( int y = cClip.top; y <= cClip.bottom; ++y )
			{
				nCurrentX = nStartX & 0xffff;
				uint32_t *pSrc = RAS_OFFSET32( pcSrc->m_pRaster, nSrcX, nSrcY, pcSrc->m_nBytesPerLine );
				uint32_t nSrc = *pSrc;
				unsigned nAlpha = nSrc >> 27;
	
				for( int x = cClip.left; x <= cClip.right; ++x )
				{
					while( nCurrentX >= 0x10000 ) {
						pSrc++;
						nSrc = *pSrc;
						nAlpha = nSrc >> 27;
						nCurrentX -= 0x10000;
					}
					if( nAlpha == ( 0xff >> 3 ) ) {
						*pDst++ = ( nSrc >> 8 & 0xf800 ) + ( nSrc >> 5 & 0x7e0 ) 
								+ ( nSrc >> 3  & 0x1f );
					} else if( nAlpha != 0x00 ) {
						uint32_t nDstColor = *pDst;
						uint32_t nSrcColor = nSrc;
						nSrcColor = ( ( nSrcColor & 0xfc00 ) << 11 ) + ( nSrcColor >> 8 & 0xf800 )
							      + ( nSrcColor >> 3 & 0x1f );
						nDstColor = ( nDstColor | nDstColor << 16 ) & 0x07e0f81f;
						nDstColor += ( nSrcColor - nDstColor ) * nAlpha >> 5;
						nDstColor &= 0x07e0f81f;
						*pDst++ = nDstColor | nDstColor >> 16;
					} else
						pDst++;
					nCurrentX += nStepX;
				}
				pDst = ( uint16_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
				nCurrentY += nStepY;	
				while( nCurrentY >= 0x10000 ) {
					nSrcY++;
					nCurrentY -= 0x10000;
				}
			}
			break;
		}
	case CS_RGB32:
	case CS_RGBA32:
		{
			uint32_t *pDst = RAS_OFFSET32( pcDst->m_pRaster, cClip.left, cClip.top, pcDst->m_nBytesPerLine );
			int nDstModulo = pcDst->m_nBytesPerLine - ( cClip.Width() + 1 ) * 4;
									
			for( int y = cClip.top; y <= cClip.bottom; ++y )
			{
				nCurrentX = nStartX & 0xffff;
				uint32_t *pSrc = RAS_OFFSET32( pcSrc->m_pRaster, nSrcX, nSrcY, pcSrc->m_nBytesPerLine );
				uint32_t nSrc = *pSrc;
				uint32_t nAlpha = nSrc >> 24;
				
				for( int x = cClip.left; x <= cClip.right; ++x )
				{
					while( nCurrentX >= 0x10000 ) {
						pSrc++;	
						nSrc = *pSrc;
						nAlpha = nSrc >> 24;
						nCurrentX -= 0x10000;
					}
					if( nAlpha == 0xff && ( pcDst->m_nFlags & Bitmap::NO_ALPHA_CHANNEL ) )
						*pDst++ = 0xff000000 | ( nSrc & 0x00ffffff );
					else if( nAlpha == 0xff ) {
						*pDst = ( *pDst & 0xff000000 ) | ( nSrc & 0x00ffffff );
						pDst++;
					}
					else if( nAlpha != 0x00 )
					{
						uint32_t nDstColor = *pDst;
						uint32_t nSrc1;
						uint32_t nDst1;
						uint32_t nDstAlpha = nDstColor & 0xff000000;
						uint32_t nSrcColor = nSrc;
						nSrc1 = nSrcColor & 0xff00ff;
						nDst1 = nDstColor & 0xff00ff;
						nDst1 = ( nDst1 + ( ( nSrc1 - nDst1 ) * nAlpha >> 8 ) ) & 0xff00ff;
						nSrcColor &= 0xff00;
						nDstColor &= 0xff00;
						nDstColor = ( nDstColor + ( ( nSrcColor - nDstColor ) * nAlpha >> 8)) & 0xff00;
						*pDst++ = nDst1 | nDstColor | nDstAlpha;
					} else
						pDst++;
					nCurrentX += nStepX;
				}
				pDst = ( uint32_t * )( ( ( uint8_t * )pDst ) + nDstModulo );
				nCurrentY += nStepY;	
				while( nCurrentY >= 0x10000 ) {
					nSrcY++;
					nCurrentY -= 0x10000;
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

/* Draws the part cClip of a bitmap that is stretched from cSrcRect to
   cDstRect. Of the modes only DM_BLEND, from 32 bits a pixel, differs from
   DM_COPY. */
void DisplayDriver::StretchBitmap( SrvBitmap * pcDst, SrvBitmap * pcSrc, const IRect & cSrcRect, const IRect & cDstRect, const IRect & cClip, int nMode )
{
	LockBitmap( pcDst, pcSrc, cSrcRect, cClip );
	if( nMode == DM_BLEND && ( pcSrc->m_eColorSpc == CS_RGB32 || pcSrc->m_eColorSpc == CS_RGBA32 ) )
		blit_convert_stretch_alpha( pcDst, pcSrc, cSrcRect, cDstRect, cClip );
	else
		blit_convert_stretch_copy( pcDst, pcSrc, cSrcRect, cDstRect, cClip );
	UnlockBitmap( pcDst, pcSrc, cSrcRect, cClip );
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
		
		if( g_bUseMMX )
		{
			mmx_render_glyph_over32( pDst, pSrc, nWidth, nHeight, nFgColor, nDstModulo, nSrcModulo,
									bNoAlphaChannel );
			emms();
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

	for( int y = 0; y < nHeight; ++y )
	{
		for( int x = 0; x < nWidth; ++x )
		{
			int nAlpha = *pSrc++;
			*pDst++ = COL_TO_RGB32( Color32_s( sFgColor.red, sFgColor.green, sFgColor.blue, int ( sFgColor.alpha * nAlpha ) / 255 ) );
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
			for( int x = 0; x < nWidth; ++x )
			{
				int nAlpha = *pSrc++;

				if( nAlpha > 0 )
				{
					*pDst = anPallette[nAlpha];
				}
				pDst++;
			}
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



















