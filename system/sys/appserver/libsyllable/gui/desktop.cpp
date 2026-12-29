
/*  libatheos.so - the highlevel API library for AtheOS
 *  Copyright (C) 1999 - 2001  Kurt Skauen
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public
 *  License along with this library; if not, write to the Free
 *  Software Foundation, Inc., 59 Temple Place - Suite 330, Boston,
 *  MA 02111-1307, USA
 */

#include <stdio.h>

#include <appserver/protocol.h>
#include <gui/desktop.h>
#include <gui/guidefines.h>
#include <util/application.h>
#include <util/message.h>
#include <util/messenger.h>

using namespace os;

class Desktop::Private
{
public:
	int m_nDesktop;
	screen_mode m_sMode;
};


Desktop::Desktop( int nDesktop )
{
	m = new Private;
	Message cDesktopParams;

	Application::GetInstance()->GetDesktopInfo( nDesktop, &cDesktopParams );

	int32_t nColorSpace;

	IPoint cResolution;

	cDesktopParams.FindInt( "desktop", &m->m_nDesktop );
	cDesktopParams.FindIPoint( "resolution", &cResolution );
	cDesktopParams.FindInt( "bytes_per_line", &m->m_sMode.m_nBytesPerLine );
	cDesktopParams.FindInt32( "color_space", &nColorSpace );
	cDesktopParams.FindFloat( "refresh_rate", &m->m_sMode.m_vRefreshRate );

	m->m_sMode.m_nWidth = cResolution.x;
	m->m_sMode.m_nHeight = cResolution.y;
	m->m_sMode.m_eColorSpace = ( color_space ) nColorSpace;
}

Desktop::~Desktop()
{
	delete m;
}



/** Return the desktop number.
 * \par Description:
 * Returns the number of the desktop this object is set to.
 * \return Desktop number.
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
int Desktop::GetDesktop() const
{
	return( m->m_nDesktop );
}


screen_mode Desktop::GetScreenMode() const
{
	return ( m->m_sMode );
}

IPoint Desktop::GetResolution() const
{
	return ( IPoint( m->m_sMode.m_nWidth, m->m_sMode.m_nHeight ) );
}

color_space Desktop::GetColorSpace() const
{
	return ( m->m_sMode.m_eColorSpace );
}

/** Change the screen mode.
 * \par Description:
 * The mode is that of all desktops. Windows that would be outside of a smaller
 * screen are moved, and maximized ones follow it.
 * \param psMode - One of the modes that Application::GetScreenModeInfo() lists.
 * \param bSave - Whether the resolution is also that of the next start.
 * \return False if the graphics driver refused the mode; the old one stays.
 *****************************************************************************/
bool Desktop::SetScreenMode( const screen_mode * psMode, bool bSave )
{
	if( Application::GetInstance()->SetScreenMode( *psMode, bSave ) == false )
	{
		return ( false );
	}
	m->m_sMode = *psMode;
	return ( true );
}

bool Desktop::SetResolution( int nWidth, int nHeight )
{
	screen_mode sMode = m->m_sMode;

	sMode.m_nWidth = nWidth;
	sMode.m_nHeight = nHeight;
	return ( SetScreenMode( &sMode ) );
}

bool Desktop::SetColorSpace( color_space eColorSpace )
{
	screen_mode sMode = m->m_sMode;

	sMode.m_eColorSpace = eColorSpace;
	return ( SetScreenMode( &sMode ) );
}

bool Desktop::SetRefreshRate( float vRefreshRate )
{
	screen_mode sMode = m->m_sMode;

	sMode.m_vRefreshRate = vRefreshRate;
	return ( SetScreenMode( &sMode ) );
}

bool Desktop::Activate() const
{
	Application::GetInstance()->SwitchDesktop( m->m_nDesktop );
	return ( true );
}



/** Minimizes all windows on the desktop(besides the dock and the desktop)
 * \par Description:
 * 
 * \param
 * \return Number of windows minimized
 * \author	Rick Caudill (rick@syllable.org)
 *****************************************************************************/
int Desktop::MinimizeAll() const
{
	Message cReq( DR_MINIMIZE_ALL );
	Message cReply;
	Application* pcApp = Application::GetInstance();
	cReq.AddInt32( "desktop", m->m_nDesktop );
	Messenger( pcApp->GetServerPort() ).SendMessage( &cReq, &cReply );
	
	int nMinimized;
	cReply.FindInt32("minimized",&nMinimized);
	return (nMinimized);
}
