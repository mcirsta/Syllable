
/*
 *  AtheMgr - System Manager for AtheOS
 *  Copyright (C) 2001 John Hall
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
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

#include <algorithm>
#include <cmath>

#include <gui/guidefines.h>

#include "meter.h"

using namespace os;

Meter::Meter( const String& cName ) : View( Rect(), cName, CF_FOLLOW_NONE, WID_WILL_DRAW | WID_FULL_UPDATE_ON_RESIZE )
{
	memset( m_anValues, 0, sizeof( m_anValues ) );
	m_nNewest = 0;
}

Point Meter::GetPreferredSize( bool bLargest ) const
{
	return ( bLargest ? Point( COORD_MAX, COORD_MAX ) : Point( 50, 15 ) );
}

Rect Meter::_GetGraph() const
{
	Rect cGraph = GetBounds();

	cGraph.Resize( 2, 2, -2, -2 );
	return ( cGraph );
}

void Meter::_DrawColumn( const Rect& cGraph, float x, uint nAge )
{
	static const Color32_s asColors[PARTS] = { Color32_s( 0, 0, 0 ), Color32_s( 80, 140, 180 ), Color32_s( 255, 0, 0 ) };
	const uint16_t* pnValues = m_anValues[( m_nNewest + nAge ) % HISTORY];
	float vBottom = cGraph.bottom;

	for( int i = 0; i < PARTS; ++i )
	{
		float vTop = cGraph.bottom + 1.0f - rintf( pnValues[i] / 65535.0f * ( cGraph.Height() + 1.0f ) );

		if( vTop <= vBottom )
		{
			SetFgColor( asColors[i] );
			DrawLine( Point( x, vBottom ), Point( x, vTop ) );
			vBottom = vTop - 1.0f;
		}
	}
}

void Meter::Paint( const Rect& cUpdateRect )
{
	Rect cGraph = _GetGraph();

	DrawFrame( GetBounds(), FRAME_RECESSED | FRAME_TRANSPARENT );
	FillRect( cGraph, Color32_s( 255, 255, 255 ) );

	float vFirst = std::max( ceilf( cUpdateRect.left ), cGraph.left );

	for( float x = std::min( floorf( cUpdateRect.right ), cGraph.right ); x >= vFirst && cGraph.right - x < HISTORY; --x )
		_DrawColumn( cGraph, x, uint( cGraph.right - x ) );
}

void Meter::AddValue( float vFirst, float vSecond, float vThird )
{
	const float avParts[PARTS] = { vFirst, vSecond, vThird };
	float vSum = 0.0f;

	m_nNewest = ( m_nNewest + HISTORY - 1 ) % HISTORY;
	for( int i = 0; i < PARTS; ++i )
	{
		vSum = std::clamp( vSum + std::max( avParts[i], 0.0f ), 0.0f, 1.0f );
		m_anValues[m_nNewest][i] = uint16_t( vSum * 65535.0f );
	}

	if( !IsVisible() )
		return;

	Rect cGraph = _GetGraph();

	ScrollRect( Rect( cGraph.left + 1, cGraph.top, cGraph.right, cGraph.bottom ), Rect( cGraph.left, cGraph.top, cGraph.right - 1, cGraph.bottom ) );
	FillRect( Rect( cGraph.right, cGraph.top, cGraph.right, cGraph.bottom ), Color32_s( 255, 255, 255 ) );
	_DrawColumn( cGraph, cGraph.right, 0 );
	Flush();
}
