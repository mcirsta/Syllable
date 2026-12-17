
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

#include <gui/checkmenu.h>
#include <gui/desktop.h>
#include <gui/image.h>
#include <gui/menu.h>
#include <gui/requesters.h>
#include <gui/tabview.h>
#include <gui/window.h>
#include <util/application.h>
#include <util/invoker.h>
#include <util/message.h>
#include <util/resources.h>
#include <util/settings.h>

#include "devicespanel.h"
#include "drivespanel.h"
#include "performancepanel.h"
#include "processpanel.h"
#include "sysinfopanel.h"

using namespace os;

static const char APP_VERSION[] = "0.3";

enum
{
	SPEED_LOW,
	SPEED_MEDIUM,
	SPEED_HIGH,
	SPEED_PAUSE,
	SPEED_COUNT
};

enum
{
	ID_QUIT = 1,
	ID_ABOUT,
	ID_PAGE,
	ID_SAVE_WINFRAME,
	ID_SPEED,	// and SPEED_*
	ID_SPEED_END = ID_SPEED + SPEED_COUNT
};

class MyWindow : public Window
{
public:
	MyWindow();

	virtual bool OkToQuit();
	virtual void TimerTick( int nID );
	virtual void HandleMessage( Message* pcMessage );

private:
	void _ShowAbout();
	void _SetSpeed( int nSpeed );
	void _UpdatePage();

	CheckMenu* m_apcSpeeds[SPEED_COUNT];
	TabView* m_pcTabs;
	PerformancePanel* m_pcPerformance;
};

MyWindow::MyWindow() : Window( Rect(), "athe_wnd", MSG_MAINWND_TITLE )
{
	Resources cResources( this_image() );
	ResStream* pcStream = cResources.GetResourceStream( "icons/icon24x24.png" );

	if( pcStream != NULL )
	{
		BitmapImage cIcon( pcStream );

		SetIcon( cIcon.LockBitmap() );
		delete pcStream;
	}

	// The menus
	const String acSpeeds[SPEED_COUNT] = {
		MSG_MAINWND_MENU_OPTIONS_SPEED_LOW, MSG_MAINWND_MENU_OPTIONS_SPEED_MEDIUM,
		MSG_MAINWND_MENU_OPTIONS_SPEED_HIGH, MSG_MAINWND_MENU_OPTIONS_SPEED_PAUSE
	};
	Menu* pcMenu = new Menu( Rect(), "Menu", ITEMS_IN_ROW, CF_FOLLOW_LEFT | CF_FOLLOW_RIGHT | CF_FOLLOW_TOP, WID_FULL_UPDATE_ON_H_RESIZE );
	Menu* pcApplication = new Menu( Rect(), MSG_MAINWND_MENU_APPLICATION, ITEMS_IN_COLUMN );
	Menu* pcOptions = new Menu( Rect(), MSG_MAINWND_MENU_OPTIONS, ITEMS_IN_COLUMN );
	Menu* pcSpeed = new Menu( Rect(), MSG_MAINWND_MENU_OPTIONS_SPEED, ITEMS_IN_COLUMN );

	pcApplication->AddItem( MSG_MAINWND_MENU_APPLICATION_ABOUT, new Message( ID_ABOUT ) );
	pcApplication->AddItem( new MenuSeparator() );
	pcApplication->AddItem( MSG_MAINWND_MENU_APPLICATION_QUIT, new Message( ID_QUIT ) );
	for( int i = 0; i < SPEED_COUNT; ++i )
	{
		m_apcSpeeds[i] = new CheckMenu( acSpeeds[i], new Message( ID_SPEED + i ), false );
		pcSpeed->AddItem( m_apcSpeeds[i] );
	}
	pcOptions->AddItem( pcSpeed );
	pcOptions->AddItem( MSG_MAINWND_MENU_OPTIONS_SAVEWINPOS, new Message( ID_SAVE_WINFRAME ) );
	pcMenu->AddItem( pcApplication );
	pcMenu->AddItem( pcOptions );

	// Where it was left, if that is on this screen
	Settings cSettings;
	Rect cDefault( 80, 60, 585, 515 );
	Point cScreen( Desktop().GetResolution() );

	cSettings.Load();

	Rect cFrame = cSettings.GetRect( "windowFrame", cDefault );

	if( cFrame.left < 0 || cFrame.top < 0 || cFrame.left > cScreen.x - 50 || cFrame.top > cScreen.y - 50 )
		cFrame = cDefault;
	SetFrame( cFrame );
	SetSizeLimits( Point( 350, 250 ), Point( COORD_MAX, COORD_MAX ) );

	Rect cBounds = GetBounds();
	float vMenuHeight = pcMenu->GetPreferredSize( false ).y;

	pcMenu->SetFrame( Rect( 0, 0, cBounds.right, vMenuHeight - 1 ) );
	pcMenu->SetTargetForItems( this );
	AddChild( pcMenu );

	// The pages
	cBounds.top = vMenuHeight;
	cBounds.Resize( 5, 5, -5, -5 );
	m_pcTabs = new TabView( cBounds, "main_tab", CF_FOLLOW_ALL, WID_WILL_DRAW | WID_FULL_UPDATE_ON_RESIZE );
	m_pcPerformance = new PerformancePanel( cBounds );
	m_pcTabs->AppendTab( MSG_TAB_SYSINFO, new SysInfoPanel( cBounds ) );
	m_pcTabs->AppendTab( MSG_TAB_DRIVES, new DrivesPanel( cBounds ) );
	m_pcTabs->AppendTab( MSG_TAB_DEVICES, new DevicesPanel( cBounds ) );
	m_pcTabs->AppendTab( MSG_TAB_PROCESSES, new ProcessPanel( cBounds ) );
	m_pcTabs->AppendTab( MSG_TAB_PERFORMANCE, m_pcPerformance );
	m_pcTabs->SetMessage( new Message( ID_PAGE ) );
	AddChild( m_pcTabs );
	m_pcTabs->SetTarget( this );

	_UpdatePage();
	_SetSpeed( SPEED_MEDIUM );
}

bool MyWindow::OkToQuit()
{
	Application::GetInstance()->PostMessage( M_QUIT );
	return ( true );
}

void MyWindow::_SetSpeed( int nSpeed )
{
	// In microseconds
	static const bigtime_t anPeriods[SPEED_COUNT] = { 2000000, 1000000, 500000, 0 };

	for( int i = 0; i < SPEED_COUNT; ++i )
		m_apcSpeeds[i]->SetChecked( i == nSpeed );
	RemoveTimer( this, 0 );
	if( nSpeed != SPEED_PAUSE )
		AddTimer( this, 0, anPeriods[nSpeed], false );
}

// Only the page that is up shows how things are
void MyWindow::_UpdatePage()
{
	static_cast<Panel*>( m_pcTabs->GetTabView( m_pcTabs->GetSelection() ) )->Update();
}

void MyWindow::TimerTick( int nID )
{
	m_pcPerformance->Sample();
	_UpdatePage();
}

void MyWindow::_ShowAbout()
{
	Alert* pcAbout = new Alert( String().Format( MSG_ABOUTWND_TITLE.c_str(), APP_VERSION ),
		String().Format( MSG_ABOUTWND_TEXT.c_str(), APP_VERSION ), Alert::ALERT_INFO, 0, MSG_ABOUTWND_OK.c_str(), NULL );

	pcAbout->Go( new Invoker() );
}

void MyWindow::HandleMessage( Message* pcMessage )
{
	int nCode = pcMessage->GetCode();

	if( nCode >= ID_SPEED && nCode < ID_SPEED_END )
	{
		_SetSpeed( nCode - ID_SPEED );
		return;
	}
	switch( nCode )
	{
		case ID_QUIT:
			OkToQuit();
			break;
		case ID_ABOUT:
			_ShowAbout();
			break;
		case ID_PAGE:
			_UpdatePage();
			break;
		case ID_SAVE_WINFRAME:
		{
			Settings cSettings;

			cSettings.SetRect( "windowFrame", GetFrame() );
			cSettings.Save();
			break;
		}
		default:
			Window::HandleMessage( pcMessage );
			break;
	}
}

class MyApp : public Application
{
public:
	MyApp() : Application( "application/x-vnd.JMH-SyllableManager" )
	{
		SetCatalog( "SysInfo.catalog" );

		Window* pcWindow = new MyWindow();

		pcWindow->Show();
		pcWindow->MakeFocus();
	}
};

int main()
{
	MyApp* pcApp = new MyApp();

	pcApp->Run();
	return ( 0 );
}
