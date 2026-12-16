/*
    A Clock of the Syllable Dock
    Based on the Launcher Clock plugin
    Copyright (C) 2002 Andrew Kennan (bewilder@stresscow.org)

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program; if not, write to the Free Software
    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*/

#include <sys/time.h>
#include <gui/font.h>
#include <gui/image.h>
#include <gui/menu.h>
#include <gui/requesters.h>
#include <gui/window.h>
#include <util/looper.h>
#include <util/messenger.h>
#include <util/resources.h>

#include <appserver/dockplugin.h>
#include "Settings.h"
#include "messages.h"

using namespace os;

static os::Color32_s BlendColours( const os::Color32_s& sColour1, const os::Color32_s& sColour2, float vBlend )
{
	int r = int( (float(sColour1.red)   * vBlend + float(sColour2.red)   * (1.0f - vBlend)) );
	int g = int( (float(sColour1.green) * vBlend + float(sColour2.green) * (1.0f - vBlend)) );
	int b = int( (float(sColour1.blue)  * vBlend + float(sColour2.blue)  * (1.0f - vBlend)) );
	if ( r < 0 ) r = 0; else if (r > 255) r = 255;
	if ( g < 0 ) g = 0; else if (g > 255) g = 255;
	if ( b < 0 ) b = 0; else if (b > 255) b = 255;
	return os::Color32_s(r, g, b, sColour1.alpha);
}

class DockClock : public View
{
	public:
		DockClock( os::DockPlugin* pcPlugin, os::Looper* pcDock );
		~DockClock();
		
		Point GetPreferredSize( bool bLargest ) const;
		
		virtual void AttachedToWindow();
		virtual void DetachedFromWindow();
		virtual void TimerTick( int nID );
		virtual void Paint( const Rect &cUpdateRect );
		
		virtual void MouseMove( const os::Point& cNewPos, int nCode, uint32_t nButtons, os::Message* pcData );
		virtual void MouseUp( const os::Point & cPosition, uint32_t nButton, os::Message * pcData );
		virtual void MouseDown( const os::Point& cPosition, uint32_t nButtons );
		virtual void HandleMessage( Message* pcMessage );
	private:
		void DisplayTime();
		void UpdateFont();
		void CloseSettings();
		
		os::BitmapImage* m_pcIcon;
		os::DockPlugin* m_pcPlugin;
		os::Looper* m_pcDock;
		bool m_bCanDrag;
		bool m_bDragging;
		
		ClockSettings m_cSettings;
		DockClockSettings* m_pcSettingsWindow;
		
		bool m_bDisplayTime;
		String m_zString;
};


//*************************************************************************************

DockClock::DockClock( DockPlugin* pcPlugin, os::Looper* pcDock ) : View( os::Rect(), "dock_clock" )
{
	m_pcPlugin = pcPlugin;
	m_pcDock = pcDock;
	m_bCanDrag = m_bDragging = false;
	m_pcIcon = NULL;
	m_bDisplayTime = true;
	m_pcSettingsWindow = NULL;
	
	m_cSettings.Load();
	UpdateFont();
	
	Menu* pcContextMenu = new Menu( Rect( 0, 0, 10, 10 ), "", ITEMS_IN_COLUMN );
	pcContextMenu->AddItem( "Preferences...", new Message( M_PREFS ) );
	pcContextMenu->AddItem( new MenuSeparator() );
	pcContextMenu->AddItem( "About Clock...", new Message( M_CLOCK_ABOUT ) );
	SetContextMenu( pcContextMenu );
}

DockClock::~DockClock()
{
	CloseSettings();
	delete( m_pcIcon );
}

void DockClock::HandleMessage( Message* pcMessage )
{
	switch( pcMessage->GetCode() )
	{
		case M_PREFS:
		{
			if( m_pcSettingsWindow == NULL )
			{
				m_pcSettingsWindow = new DockClockSettings( m_cSettings, Messenger( this ) );
				m_pcSettingsWindow->CenterInScreen();
				m_pcSettingsWindow->Show();
			}
			m_pcSettingsWindow->MakeFocus();
			break;
		}
		case M_CLOCK_ABOUT:
		{
			//Display copyright notice
			Alert *pcAlert = new Alert("Copyright Notice",
				"Clock 1.0\n"
				"Copyright (C) 2006 Arno Klenke\n"
				"Copyright (C) 2006 Rick Caudill\n\n"
				"Clock comes with ABSOLUTELY NO WARRANTY.\n"
				"This is free software, and is distributed under the\n"
				"GNU General Public License.\n\n"
				"See http://www.gnu.org for details.",
			Alert::ALERT_INFO, 0, "Ok", NULL );
			pcAlert->Go(new Invoker());
			break;
		}
		case M_APPLY:
		{
			m_cSettings = *pcMessage;
			m_cSettings.Save();
			CloseSettings();
			UpdateFont();
			
			/* The text may need another place now */
			os::Message cMsg( os::DOCK_UPDATE_FRAME );
			m_pcDock->PostMessage( &cMsg, m_pcDock );
			DisplayTime();
			break;
		}
		case M_CANCEL:
			CloseSettings();
			break;
		default:
			View::HandleMessage( pcMessage );
			break;
	}
}

void DockClock::CloseSettings()
{
	if( m_pcSettingsWindow != NULL )
		m_pcSettingsWindow->Terminate();
	m_pcSettingsWindow = NULL;
}

void DockClock::AttachedToWindow()
{
	GetContextMenu()->SetTargetForItems( this );
	DisplayTime();
}

void DockClock::DetachedFromWindow()
{
	GetWindow()->RemoveTimer( this, 0 );
}

void DockClock::TimerTick( int nID )
{
	DisplayTime();
}

void DockClock::UpdateFont()
{
	String cFamily = m_cSettings.GetFontFamily();
	Font* pcFont = new Font();

	if( pcFont->SetFamilyAndStyle( cFamily.c_str(), "Regular" ) != 0 &&
		pcFont->SetFamilyAndStyle( cFamily.c_str(), "Roman" ) != 0 &&
		pcFont->SetFamilyAndStyle( cFamily.c_str(), "Book" ) != 0 )
	{
		pcFont->SetProperties( DEFAULT_FONT_REGULAR );
	}

	pcFont->SetFlags( FPF_SMOOTHED );
	pcFont->SetSize( m_cSettings.GetFontSize() );
	SetFont( pcFont );
	pcFont->Release();
}

/* Shows the time or the date, and comes back when that changes: at the next
   second if the seconds are shown, or else at the next minute. */
void DockClock::DisplayTime()
{
	String zFormat = m_bDisplayTime ? m_cSettings.GetTimeFormat() : m_cSettings.GetDateFormat();
	struct timeval sNow;

	gettimeofday( &sNow, NULL );
	bigtime_t nWait = 1000000 - sNow.tv_usec;
	if( zFormat.str().find( "%S" ) == std::string::npos )
		nWait += ( 59 - sNow.tv_sec % 60 ) * 1000000LL;
	GetWindow()->AddTimer( this, 0, nWait, true );

	m_zString = FormatNow( zFormat );
	Invalidate();
	Flush();
}

void DockClock::Paint( const Rect &cUpdateRect )
{
	Rect cBounds = GetBounds();
	
	os::Color32_s sCurrentColor = BlendColours(get_default_color(os::COL_SHINE),  get_default_color(os::COL_NORMAL_WND_BORDER), 0.5f);
	os::Color32_s sBottomColor = BlendColours(get_default_color(os::COL_SHADOW), get_default_color(os::COL_NORMAL_WND_BORDER), 0.5f);
	
	os::Color32_s sColorStep = os::Color32_s( ( sCurrentColor.red-sBottomColor.red ) / 30, 
											( sCurrentColor.green-sBottomColor.green ) / 30, 
											( sCurrentColor.blue-sBottomColor.blue ) / 30, 0 );
	
	if( cUpdateRect.DoIntersect( os::Rect( 0, 0, GetBounds().right, 29 ) ) )
	{
		sCurrentColor.red -= (int)cUpdateRect.top * sColorStep.red;
		sCurrentColor.green -= (int)cUpdateRect.top * sColorStep.green;
		sCurrentColor.blue -= (int)cUpdateRect.top * sColorStep.blue;
		for( int i = (int)cUpdateRect.top; i < ( (int)cUpdateRect.bottom < 30 ? (int)cUpdateRect.bottom + 1 : 30 ); i++ )
		{
			SetFgColor( sCurrentColor );
			DrawLine( os::Point( cUpdateRect.left, i ), os::Point( cUpdateRect.right, i ) );
			sCurrentColor.red -= sColorStep.red;
			sCurrentColor.green -= sColorStep.green;
			sCurrentColor.blue -= sColorStep.blue;
		}
	}
	
	float fWidth = GetStringWidth( m_zString );
	font_height sHeight;
	GetFontHeight( &sHeight );
	float fHeight = sHeight.descender;
	
	float x = ( cBounds.Width() / 2.0f) - (fWidth / 2.0f);
	float y = 4.0f + (cBounds.Height()+1.0f)*0.5f - fHeight*0.5f + sHeight.descender;

	if( m_cSettings.GetFrame() )
		DrawFrame( cBounds, FRAME_RECESSED);

	SetFgColor( m_cSettings.GetTextColor() );
	
	MovePenTo( x,y );
  	DrawString( m_zString );
}

Point DockClock::GetPreferredSize( bool bLargest ) const
{
	/* A date, so that the clock keeps its place */
	float fWidth = GetStringWidth( "Sat Mar 12, 2005" );
	font_height sHeight;
	GetFontHeight( &sHeight );
	
	return Point( fWidth + 16, sHeight.ascender + sHeight.descender + sHeight.line_gap + 8 );
}

void DockClock::MouseMove( const os::Point& cNewPos, int nCode, uint32_t nButtons, os::Message* pcData )
{
	if( nCode != MOUSE_ENTERED && nCode != MOUSE_EXITED )
	{
		/* Create dragging operation */
		if( m_bCanDrag )
		{
			m_bDragging = true;
			if( m_pcIcon == NULL )
			{
				os::Resources cResources( m_pcPlugin->GetPluginId() );
				os::ResStream* pcStream = cResources.GetResourceStream( "icon48x48.png" );
				m_pcIcon = new os::BitmapImage( pcStream );
				delete( pcStream );
			}
			os::Message cMsg;
			BeginDrag( &cMsg, os::Point( m_pcIcon->GetBounds().Width() / 2,
											m_pcIcon->GetBounds().Height() / 2 ), m_pcIcon->LockBitmap() );
			m_bCanDrag = false;
		}
	}
	os::View::MouseMove( cNewPos, nCode, nButtons, pcData );
}


void DockClock::MouseUp( const os::Point & cPosition, uint32_t nButtons, os::Message * pcData )
{
	if( m_bDragging && !GetWindow()->GetFrame().DoIntersect( ConvertToScreen( cPosition ) ) )
	{
		/* Remove ourself from the dock */
		os::Message cMsg( os::DOCK_REMOVE_PLUGIN );
		cMsg.AddPointer( "plugin", m_pcPlugin );
		m_pcDock->PostMessage( &cMsg, m_pcDock );
		return;
	}
	m_bDragging = false;
	m_bCanDrag = false;
	os::View::MouseUp( cPosition, nButtons, pcData );
}

void DockClock::MouseDown( const os::Point& cPosition, uint32_t nButtons )
{
	MakeFocus( true );
	
	if( nButtons == os::MOUSE_BUT_LEFT )
	{
		m_bCanDrag = true;
		m_bDisplayTime = !m_bDisplayTime;
		DisplayTime();
	}
	os::View::MouseDown( cPosition, nButtons );
}
//*************************************************************************************

class DockClockPlugin : public os::DockPlugin
{
public:
	DockClockPlugin()
	{
		m_pcView = NULL;
	}
	~DockClockPlugin()
	{
	}
	status_t Initialize()
	{
		m_pcView = new DockClock( this, GetApp() );
		AddView( m_pcView );
		return( 0 );
	}
	void Delete()
	{
		RemoveView( m_pcView );
	}
	os::String GetIdentifier()
	{
		return( "Clock" );
	}
private:
	DockClock* m_pcView;
};

extern "C"
{
DockPlugin* init_dock_plugin()
{
	return( new DockClockPlugin() );
}
}
