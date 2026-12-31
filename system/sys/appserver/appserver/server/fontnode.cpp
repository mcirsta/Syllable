
/*
 *  The AtheOS application server
 *  Copyright (C) 1999 - 2001 Kurt Skauen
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

#include <stdio.h>
#include "fontnode.h"
#include "sfont.h"
#include "config.h"

#include <util/messenger.h>
#include <float.h>

using namespace os;

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

FontNode::FontNode():m_cDependenciesMutex( "fnode_dep_mutex" )
{
	m_pcFont = NULL;
	m_pcInstance = NULL;

	m_cProperties.m_nPointSize = 63;
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

FontNode::~FontNode()
{
	/* The font finds its instances by their properties: none may be found
	 * that is about to go */
	g_cFontLock.Lock();
	if( m_pcInstance != NULL )
	{
		m_pcInstance->Release();
	}
	g_cFontLock.Unlock();
}

Glyph *FontNode::GetGlyph( int nChar )
{
	if( m_pcFont != NULL && m_pcInstance != NULL )
	{
		return ( m_pcInstance->GetGlyph( m_pcInstance->CharToUnicode( nChar ) ) );
	}
	else
	{
		return ( NULL );
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

status_t FontNode::SetFamilyAndStyle( const std::string & cFamily, const std::string & cStyle )
{
	g_cFontLock.Lock();

	font_properties sProp;

	if( strcmp( cFamily.c_str(), SYS_FONT_FAMILY ) == 0 )
	{
		if( strcmp( cStyle.c_str(), SYS_FONT_FIXED ) == 0 )
		{
			sProp = *AppserverConfig::GetInstance()->GetFontConfig( DEFAULT_FONT_FIXED );
			g_cFontLock.Unlock();
			return ( SetFamilyAndStyle( sProp.m_cFamily, sProp.m_cStyle ) );
		}
		if( strcmp( cStyle.c_str(), SYS_FONT_PLAIN ) == 0 )
		{
			sProp = *AppserverConfig::GetInstance()->GetFontConfig( DEFAULT_FONT_REGULAR );
			g_cFontLock.Unlock();
			return ( SetFamilyAndStyle( sProp.m_cFamily, sProp.m_cStyle ) );
		}
		if( strcmp( cStyle.c_str(), SYS_FONT_BOLD ) == 0 )
		{
			sProp = *AppserverConfig::GetInstance()->GetFontConfig( DEFAULT_FONT_BOLD );
			g_cFontLock.Unlock();
			return ( SetFamilyAndStyle( sProp.m_cFamily, sProp.m_cStyle ) );
		}
	}

	SFont *pcFont = FontServer::GetInstance()->OpenFont( cFamily, cStyle );

	/* Without the new font the node keeps the one it has */
	if( NULL != pcFont )
	{
		SFontInstance *previous = m_pcInstance;
		m_pcFont = pcFont;
		if( m_pcFont->IsScalable() == false )
		{
			float vSize = float ( m_cProperties.m_nPointSize ) / 64.0f;

			SnapPointSize( &vSize );
			m_cProperties.m_nPointSize = int ( vSize * 64.0f );
		}
		m_pcInstance = m_pcFont->OpenInstance( m_cProperties );
		if( previous )
			previous->Release();
		g_cFontLock.Unlock();
		return ( 0 );
	}
	fprintf( stderr, "Error : FontNode::SetFamilyAndStyle() failed to open font %s %s\n", cFamily.c_str(), cStyle.c_str() );
	g_cFontLock.Unlock();
	return ( -1 );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

status_t FontNode::_SetProperties( const FontProperty & cFP )
{
	if( m_pcInstance != NULL )
	{
		/* A draw can drop its reference here. Keep the old instance
		 * until its replacement owns the face, even after a rescan. */
		if( m_pcInstance->GetRefCount() > 1 || m_pcFont->IsDeleted() )
		{
			SFontInstance *previous = m_pcInstance;
			m_pcInstance = m_pcFont->OpenInstance( cFP );
			previous->Release();
		}
		else
		{
			SFontInstance *pcInstance = m_pcFont->FindInstance( cFP );

			if( pcInstance != NULL )
			{
				/* This is the one that the node has if only flags change
				 * that the glyphs do not depend on */
				pcInstance->AddRef();
				m_pcInstance->Release();
				m_pcInstance = pcInstance;
			}
			else
			{
				m_pcInstance->SetProperties( cFP );
			}
		}
	}

	if( NULL != m_pcInstance )
	{
		m_cProperties = cFP;

		g_cFontLock.Unlock();
		return ( 0 );
	}
	else
	{
		fprintf( stderr, "ERROR : FontNode::SetProperties() called on node without an instance\n" );
		g_cFontLock.Unlock();
		return ( -1 );
	}
}

status_t FontNode::SetProperties( const FontProperty & cFP )
{
	g_cFontLock.Lock();

	if( cFP.m_nPointSize == m_cProperties.m_nPointSize && cFP.m_nShear == m_cProperties.m_nShear && cFP.m_nFlags == m_cProperties.m_nFlags && cFP.m_nRotation == m_cProperties.m_nRotation )
	{
		g_cFontLock.Unlock();
		return ( 0 );
	}

	return _SetProperties( cFP );
}

status_t FontNode::SetProperties( int nSize, int nShear, int nRotation, uint32_t nFlags )
{
	g_cFontLock.Lock();

	if( nSize == m_cProperties.m_nPointSize && nShear == m_cProperties.m_nShear && nRotation == m_cProperties.m_nRotation && nFlags == m_cProperties.m_nFlags )
	{
		g_cFontLock.Unlock();
		return ( 0 );
	}

	return _SetProperties( FontProperty( nSize, nShear, nRotation, nFlags ) );
}

status_t FontNode::SetProperties( const os::font_properties & sProps )
{
	g_cFontLock.Lock();
	if( NULL != m_pcInstance )
	{
		if( m_pcFont == NULL )
		{
			fprintf( stderr, "Error: FontNode::SetProperties() FontNode have font-instance but no font\n" );
		}
		m_pcInstance->Release();
		m_pcInstance = NULL;
	}

	m_cProperties.m_nPointSize = int ( sProps.m_vSize * 64.0f );
	m_cProperties.m_nShear = int ( ( sProps.m_vShear / 360.0f ) * ( 6.283185f * 0x10000f ) );
	m_cProperties.m_nRotation = int ( ( sProps.m_vRotation / 360.0f ) * ( 6.283185f * 0x10000f ) );

	m_cProperties.m_nFlags = sProps.m_nFlags;

	m_pcFont = FontServer::GetInstance()->OpenFont( sProps.m_cFamily, sProps.m_cStyle );

	if( NULL != m_pcFont )
	{
		if( m_pcFont->IsScalable() == false )
		{
			float vSize = float ( m_cProperties.m_nPointSize ) / 64.0f;

			SnapPointSize( &vSize );
			m_cProperties.m_nPointSize = int ( vSize * 64.0f );
		}
		m_pcInstance = m_pcFont->OpenInstance( m_cProperties );
		g_cFontLock.Unlock();
		return ( 0 );
	}
	fprintf( stderr, "Error : FontNode::SetProperties() failed to open font\n" );
	g_cFontLock.Unlock();
	return ( -1 );

}

void FontNode::SnapPointSize( float *pvSize ) const
{
	if( m_pcFont == NULL || m_pcFont->IsScalable() )
	{
		return;
	}
	const Font::size_list_t &cSizeList = m_pcFont->GetBitmapSizes();
	float vSize = *pvSize;
	float vClosest = vSize;
	float vMinDelta = FLT_MAX;

	for( uint i = 0; i < cSizeList.size(); ++i )
	{
		float vDelta = fabs( cSizeList[i] - vSize );

		if( vDelta < vMinDelta )
		{
			vMinDelta = vDelta;
			vClosest = cSizeList[i];
		}
	}
	*pvSize = vClosest;
}

FontNode::DependencyList_t::iterator FontNode::AddDependency( os::Messenger * pcTarget, void *pView )
{
	DependencyList_t::iterator i;

	m_cDependenciesMutex.Lock();
	i = m_cDependencies.insert( m_cDependencies.end(), std::make_pair( pcTarget, pView ) );
	m_cDependenciesMutex.Unlock();
	return ( i );
}

void FontNode::RemoveDependency( DependencyList_t::iterator &cIterator )
{
	m_cDependenciesMutex.Lock();
	m_cDependencies.erase( cIterator );
	m_cDependenciesMutex.Unlock();
}

void FontNode::NotifyDependent() const
{
	m_cDependenciesMutex.Lock();
	for( DependencyList_t::const_iterator i = m_cDependencies.begin(); i != m_cDependencies.end(  ); ++i )
	{
		try
		{
			Message cMsg( M_FONT_CHANGED );

			cMsg.AddPointer( "_widget", ( *i ).second );
			( *i ).first->SendMessage( &cMsg );
		} catch( ... )
		{
		}
	}
	m_cDependenciesMutex.Unlock();
}
