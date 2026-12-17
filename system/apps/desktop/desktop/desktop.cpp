/*  Syllable Desktop
 *  Copyright (C) 2003 Arno Klenke
 *
 *  Andreas Benzler 2006 - some font functions and clean ups.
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
 
#include <appserver/defaults.h>
#include <gui/image.h>
#include <gui/desktop.h>
#include <sys/stat.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <syllable/filesystem.h>
#include <util/application.h>
#include <util/settings.h>
#include <storage/file.h>
#include <storage/path.h>
#include "desktop.h"
#include "messages.h"
#include "resources/desktop.h"

#define WALLPAPERS "/usr/share/wallpapers/"
#define STARTUP "Settings/Desktop/Startup"	/* in the home directory */

/* Gives a directory of the user an icon of the system */
static void set_icon( const os::String& zDirectory, const os::String& zIcon )
{
	int nFile = open( zDirectory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC );
	if( nFile < 0 )
		return;
	if( write_attr( nFile, "os::Icon", ATTR_TYPE_STRING, zIcon.c_str(), zIcon.Length() ) < 0 )
		perror( zDirectory.c_str() );
	close( nFile );
}

/* Makes the directory of the desktop, with its first icons, the user's other
   directories and the trash when they are not there. What the user deletes
   stays away. */
static void make_places( const os::String& zHome, const os::String& zDesktop )
{
	const os::String zTrash = zHome + "/Trash";

	if( mkdir( zTrash.c_str(), 0700 ) == 0 )
		set_icon( zTrash, SYLLABLE_ICONS "trash.png" );
	if( mkdir( zDesktop.c_str(), 0700 ) < 0 )
		return;
	set_icon( zHome, SYLLABLE_ICONS "home.png" );
	for( const char* pzDirectory : { "Documents", "Movies", "Music", "Pictures", "Settings", "Settings/Desktop", STARTUP } )
		if( mkdir( ( zHome + "/" + pzDirectory ).c_str(), 0700 ) < 0 && errno != EEXIST )
			perror( pzDirectory );

	const struct
	{
		os::String zName;
		os::String zTarget;
	} asIcons[] = {
		{ MSG_DESKTOP_SYMLINKS_HOME, zHome },
		{ MSG_DESKTOP_SYMLINKS_SETTINGS, "/usr/bin/Settings" },
		{ MSG_DESKTOP_SYMLINKS_TERMINAL, "/usr/bin/aterm" },
		{ MSG_DESKTOP_SYMLINKS_TRASH, zTrash },
	};
	for( const auto& sIcon : asIcons )
		if( symlink( sIcon.zTarget.c_str(), ( zDesktop + "/" + sIcon.zName ).c_str() ) < 0 )
			perror( sIcon.zTarget.c_str() );
}

static os::Rect get_screen()
{
	os::Desktop cDesktop;
	return( os::Rect( os::Point( 0, 0 ), os::Point( cDesktop.GetResolution() ) - os::Point( 1, 1 ) ) );
}

Desktop::Desktop( bool bStartup ) : os::Window( get_screen(), "desktop", MSG_DESKTOP_TITLE, os::WND_NO_BORDER | os::WND_BACKMOST, os::ALL_DESKTOPS )
{
	const char* pzHome = getenv( "HOME" );
	const os::String zHome = pzHome != NULL ? pzHome : "/";
	const os::String zDesktop = zHome + "/Desktop";
	
	make_places( zHome, zDesktop );
	
	/* Create icon view */
	m_pcView = new os::IconDirectoryView( GetBounds(), zDesktop, os::CF_FOLLOW_ALL );
	m_pcView->SetDirChangeMsg( new os::Message( M_CHANGE_DIR ) );
	m_pcView->SetDirectoryLocked( true );
	m_pcView->SetView( os::IconView::VIEW_ICONS_DESKTOP );
	m_pcView->SetBackgroundColor( os::Color32_s( 58, 110, 170 ) );
	m_pcView->SetTextColor( os::Color32_s( 255, 255, 255 ) );
	
	/* Load settings */
	os::Settings cSettings;
	cSettings.Load();
	m_zBackground = cSettings.GetString( "background_image", os::DEFAULT_WALLPAPER );
	m_bSingleClick = cSettings.GetBool( "single_click", false );
	m_bFontShadows = cSettings.GetBool( "desktop_font_shadow", true );
	m_bStartup = bStartup;
	m_pcManager = NULL;

	LoadBackground();
	ShowFontShadow();
	m_pcView->SetSingleClick( m_bSingleClick );
	
	AddChild( m_pcView );
	m_pcView->MakeFocus();
	
	/* Register calls  */
	const struct
	{
		const char* pzName;
		const char* pzDescription;
		int nCode;
	} asCalls[NUM_CALLS] = {
		{ "os/Desktop/SetSingleClickInterface", "Enables/Disables the single-click interface", M_SET_SINGLE_CLICK },
		{ "os/Desktop/GetSingleClickInterface", "Returns whether the single-click interface is enabled", M_GET_SINGLE_CLICK },
		{ "os/Desktop/GetDesktopFontShadow", "Gets current state of font shadow", M_GET_DESKTOP_FONT_SHADOW },
		{ "os/Desktop/SetDesktopFontShadow", "Enables/Disables font shadow", M_SET_DESKTOP_FONT_SHADOW },
		{ "os/Desktop/GetBackgroundImage", "Returns the current background image", M_GET_BACKGROUND },
		{ "os/Desktop/SetBackgroundImage", "Sets the current background image", M_SET_BACKGROUND },
		{ "os/Desktop/Refresh", "Refreshes the desktop", M_REFRESH },
	};
	for( int i = 0; i < NUM_CALLS; i++ )
		m_apcCalls[i] = os::Event::Register( asCalls[i].pzName, asCalls[i].pzDescription, os::Application::GetInstance(), asCalls[i].nCode );
	PostSingleClick();
	
	/* The registrar knows the icons. It may be started after the desktop: the
	   event comes when it is there. */
	m_pcRegistrarEv = new os::Event();
	m_pcRegistrarEv->SetToRemote( "os/Registrar/AppList", -1 );
	m_pcRegistrarEv->SetMonitorEnabled( true, this, M_REGISTRAR );
}

Desktop::~Desktop()
{
	for( os::Event* pcCall : m_apcCalls )
		delete( pcCall );
	delete( m_pcRegistrarEv );
	if( m_pcManager )
		m_pcManager->Put();
}

void Desktop::HandleMessage( os::Message* pcMessage )
{
	switch( pcMessage->GetCode() )
	{
		case M_CHANGE_DIR:
		{
			/* The program for directories opens it */
			os::String zPath;
			if( m_pcManager && pcMessage->FindString( "file/path", &zPath ) == 0 )
				m_pcManager->Launch( this, zPath );
			break;
		}
		
		case M_REGISTRAR:
		{
			bool bEnded;
			if( m_pcManager || pcMessage->FindBool( "event_unregistered", &bEnded ) == 0 )
				break;
			try
			{
				m_pcManager = os::RegistrarManager::Get();
				m_pcView->ReRead();
				if( m_bStartup )
					OpenStartupFiles();
			} catch( ... )
			{
			}
			break;
		}
		
		case M_REFRESH:
		{
			m_pcView->SetSelectionColor(os::get_default_color(os::COL_ICON_SELECTED));
			m_pcView->Layout();
			break;
		}
		
		default:
			os::Window::HandleMessage( pcMessage );
	}
}

bool Desktop::OkToQuit()
{
	return( false );
}

void Desktop::ScreenModeChanged( const os::IPoint& cRes, os::color_space eSpace )
{
	/* The view follows */
	SetFrame( get_screen() );
	LoadBackground();
}

void Desktop::DesktopActivated( int nDesktop, bool bActive )
{
	if( bActive && GetFrame() != get_screen() )
		ScreenModeChanged( os::IPoint( get_screen().Size() ), os::CS_NO_COLOR_SPACE );
}

static int is_startup_file( const struct dirent* psEntry )
{
	return( psEntry->d_name[0] != '.' && strstr( psEntry->d_name, "Disabled" ) == NULL );
}

/* Opens all in the user's startup directory, as a double click does: programs
   and documents, or links to them. */
void Desktop::OpenStartupFiles()
{
	const os::String zDirectory = m_pcView->GetPath() + "/../" STARTUP "/";
	struct dirent** ppsFiles;
	int nCount = scandir( zDirectory.c_str(), &ppsFiles, is_startup_file, alphasort );

	if( nCount < 0 )
		return;
	for( int i = 0; i < nCount; i++ )
	{
		if( m_pcManager->Launch( this, zDirectory + ppsFiles[i]->d_name, false ) < 0 )
			fprintf( stderr, "Desktop: cannot open the startup file %s\n", ppsFiles[i]->d_name );
		free( ppsFiles[i] );
	}
	free( ppsFiles );
}

/* These are called in the application's thread: the window's may be drawing */

/* Other programs follow the single-click interface */
void Desktop::PostSingleClick()
{
	os::Message cMsg;
	cMsg.AddBool( "single_click", m_bSingleClick );
	m_apcCalls[SET_SINGLE_CLICK]->PostEvent( &cMsg );
}

/* White shadow is none, with white text */
void Desktop::ShowFontShadow()
{
	m_pcView->SetTextShadowColor( m_bFontShadows ? os::Color32_s( 80, 80, 80 ) : os::Color32_s( 255, 255, 255 ) );
}

void Desktop::SetBackground( os::String zBackground )
{
	os::AutoLocker cLock( GetMutex().get() );

	m_zBackground = zBackground;
	
	LoadBackground();
	SaveSettings();
}

void Desktop::SetSingleClick( bool bSingleClick )
{
	os::AutoLocker cLock( GetMutex().get() );

	m_bSingleClick = bSingleClick;
	PostSingleClick();
	m_pcView->SetSingleClick( bSingleClick );
	SaveSettings();
}

void Desktop::SetDesktopFontShadow( bool bDesktopFontShadow )
{
	os::AutoLocker cLock( GetMutex().get() );

	m_bFontShadows = bDesktopFontShadow;
	ShowFontShadow();
	SaveSettings();
}
		
void Desktop::SaveSettings()
{
	os::Settings cSettings;
	cSettings.SetString( "background_image", m_zBackground );
	cSettings.SetBool( "single_click", m_bSingleClick );
	cSettings.SetBool( "desktop_font_shadow", m_bFontShadows );
	cSettings.Save();
}

/* Loads the picture, "None" for none, in the size of the screen. The view
   deletes the one that it had. */
void Desktop::LoadBackground()
{
	os::BitmapImage* pcImage = NULL;
	
	if( m_zBackground != "None" )
	{
		try
		{
			os::File cFile( os::String( WALLPAPERS ) + m_zBackground );
			os::Point cSize( os::Desktop().GetResolution() );
			pcImage = new os::BitmapImage( &cFile );
			if( pcImage->GetSize() != cSize )
				pcImage->SetSize( cSize );
		} catch( ... )
		{
			fprintf( stderr, "Desktop: cannot load the picture %s\n", m_zBackground.c_str() );
			delete( pcImage );
			pcImage = NULL;
		}
	}
	m_pcView->SetBackground( pcImage );
}
