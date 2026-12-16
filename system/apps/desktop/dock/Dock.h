/*  Syllable Dock
 *  Copyright (C) 2003 Arno Klenke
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
 
#ifndef _DOCK_H_
#define _DOCK_H_

#include <gui/window.h>
#include <gui/view.h>
#include <gui/desktop.h>
#include <gui/bitmap.h>
#include <gui/imagebutton.h>
#include <gui/stringview.h>
#include <util/resources.h>
#include <util/application.h>
#include <util/message.h>
#include <util/event.h>
#include <appserver/dockplugin.h>
#include "DockMenu.h"
#include <storage/registrar.h>

class DockWin;

#define ICON_SYLLABLE "ICON_SYLLABLE"

class DockIcon
{
public:
	DockIcon( os::String zID, os::String zTitle )
	{
		m_zTitle = zTitle;
		m_zID = zID;
		m_pcBitmap = new os::BitmapImage();
		m_pcMinimizedBitmap = NULL;
		m_nHandle = -1;
		m_bMinimized = false;
		m_bVisible = true;
		m_hMsgPort = -1;
		m_nDesktopMask = 0;
	}
	~DockIcon()
	{
		delete( m_pcMinimizedBitmap );
		delete( m_pcBitmap );
	}
	DockIcon( const DockIcon& ) = delete;
	DockIcon& operator=( const DockIcon& ) = delete;
	port_id GetMsgPort() { return( m_hMsgPort ); }
	void SetMsgPort( port_id hPort ) { m_hMsgPort = hPort; }
	os::String GetID() { return( m_zID ); }
	os::String GetTitle() { return( m_zTitle ); }
	void SetTitle( os::String zTitle ) { m_zTitle = zTitle; }
	os::BitmapImage* GetBitmap()
	{
		return( m_pcBitmap );
	}
	os::BitmapImage* GetMinimizedBitmap()
	{
		if( m_pcMinimizedBitmap == NULL )
		{
			m_pcMinimizedBitmap = new os::BitmapImage();
			os::Bitmap* pcBitmap = m_pcBitmap->LockBitmap();
			m_pcMinimizedBitmap->SetBitmapData( pcBitmap->LockRaster(), os::IPoint( 24, 24 ), os::CS_RGB32 );
			m_pcMinimizedBitmap->ApplyFilter( os::Image::F_GRAY );
			m_pcBitmap->UnlockBitmap();
		}
		return( m_pcMinimizedBitmap );
	}
	/* The bitmap has changed: the minimized one is made again */
	void BitmapChanged()
	{
		delete( m_pcMinimizedBitmap );
		m_pcMinimizedBitmap = NULL;
	}
	int64_t GetHandle()
	{
		return( m_nHandle );
	}
	void SetHandle( int64_t nHandle ) { m_nHandle = nHandle; }
	bool GetVisible( uint32_t nDesktopMask )
	{
		return( ( m_bVisible || m_bMinimized ) && ( nDesktopMask & m_nDesktopMask ) );
	}
	void SetVisible( bool bVisible ) { m_bVisible = bVisible; }
	bool GetMinimized()
	{
		return( m_bMinimized );
	}
	void SetMinimized( bool bMinimized ) { m_bMinimized = bMinimized; }
	uint32_t GetDesktopMask()
	{
		return( m_nDesktopMask );
	}
	void SetDesktopMask( uint32_t nMask ) { m_nDesktopMask = nMask; }
private:
	os::String m_zID;
	os::String m_zTitle;
	bool m_bVisible;
	bool m_bMinimized;
	os::BitmapImage* m_pcBitmap;
	os::BitmapImage* m_pcMinimizedBitmap;
	int64_t m_nHandle;
	port_id m_hMsgPort;
	uint32_t m_nDesktopMask;
};

class DockView : public os::View
{
public:
	DockView( DockWin* pcWin, os::Rect cFrame );
	~DockView();
	virtual void Paint( const os::Rect& cUpdate );
	virtual void MouseMove( const os::Point& cNewPos, int nCode, uint32_t nButtons, os::Message* pcData );
	virtual void MouseUp( const os::Point & cPosition, uint32_t nButton, os::Message * pcData );
	void SetSyllableMenuClosed();
	void UpdateSyllableMenu();
	void DeleteSyllableMenu();
	void DeselectIcon();
private:
	os::Rect GetIconFrame( int nIcon );
	int m_nCurrentIcon;
	os::BitmapImage* m_pcCurrentIcon;
	os::Window* m_pcCurrentInfo;
	DockWin* m_pcWin;
	bool m_bSyllableMenuOpened;
	bool m_bSyllableMenuOld;	/* the applications changed while it was open */
	DockMenu* m_pcSyllableMenu;
};

class DockWin : public os::Window
{
public:
	DockWin();
	~DockWin();
	os::Rect GetDockFrame();
	void EndSession( int nAction );
	virtual void HandleMessage( os::Message* pcMessage );
	virtual bool OkToQuit();
	void LoadSettings();
	void SaveSettings();
	void AddPlugin( os::String zPath );
	void UpdatePlugins();
	void DeletePlugin( os::DockPlugin* pcPlugin );
	void UpdateWindows( os::Message* pcMessage );
	void UpdateWindowArea();
	virtual void ScreenModeChanged( const os::IPoint& cNewRes, os::color_space eSpace );
	virtual void DesktopActivated( int nDesktop, bool bActive );
	int GetDesktop() { return( m_pcDesktop->GetDesktop() ); }
	const std::vector<DockIcon*>& GetIcons() const { return( m_pcIcons ); }
	os::RegistrarManager* GetRegistrar();
	const std::vector<os::DockPlugin*>& GetPlugins() const { return( m_pcPlugins ); }
	os::alignment GetPosition() { return( m_eAlign ); }
	void SetPosition( os::alignment eAlign );
	void UpdatePluginsEvent();
	void UpdatePositionEvent();
private:
	os::alignment m_eAlign;
	DockView* m_pcView;
	os::Desktop* m_pcDesktop;
	os::BitmapImage* m_pcDefaultWindowIcon;
	DockIcon* m_pcSyllableIcon;
	std::vector<DockIcon*> m_pcIcons;
	std::vector<os::DockPlugin*> m_pcPlugins;
	std::vector<os::View*> m_pcPluginViews;
	os::RegistrarManager* m_pcManager;
	os::Event* m_pcWindowEv;
	os::Event* m_pcGetPluginsEv;
	os::Event* m_pcSetPluginsEv;
	os::Event* m_pcGetPosEv;
	os::Event* m_pcSetPosEv;
	os::Event* m_pcAppListEv;
};


class DockApp : public os::Application
{
public:
	DockApp( const char* pzMimeType );
	~DockApp();
	virtual bool OkToQuit();
	virtual void HandleMessage( os::Message* pcMessage );
private:
	DockWin* m_pcWindow;
};

#endif
