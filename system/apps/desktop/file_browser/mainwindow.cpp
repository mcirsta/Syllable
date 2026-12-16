/*  Syllable FileBrowser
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
 


#include <gui/desktop.h>
#include <gui/layoutview.h>
#include <gui/menu.h>
#include <gui/popupmenu.h>
#include <gui/requesters.h>
#include <util/resources.h>
#include <util/settings.h>
#include <storage/fsnode.h>
#include <storage/path.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include "mainwindow.h"
#include "messages.h"
#include "resources/FileBrowser.h"

/* A picture of the program */
static os::BitmapImage* LoadPicture( os::Resources* pcResources, const char* pzName )
{
	os::ResStream* pcStream = pcResources->GetResourceStream( pzName );
	os::BitmapImage* pcImage = new os::BitmapImage( pcStream );
	delete( pcStream );
	return( pcImage );
}

/* The bar of the buttons, with a line above and below it */
class BrowserBar : public os::LayoutView
{
public:
	BrowserBar( const os::Rect& cFrame ) : os::LayoutView( cFrame, "toolbar", NULL, os::CF_FOLLOW_LEFT | os::CF_FOLLOW_TOP | os::CF_FOLLOW_RIGHT ) {}

	void Paint( const os::Rect& cUpdate )
	{
		float vWidth = GetBounds().Width();
		float vHeight = GetBounds().Height();

		FillRect( cUpdate, get_default_color( os::COL_NORMAL ) );
		SetFgColor( 10, 10, 10 );
		DrawLine( os::Point( 0, 0 ), os::Point( vWidth, 0 ) );
		SetFgColor( get_default_color( os::COL_SHINE ) );
		DrawLine( os::Point( 0, 1 ), os::Point( vWidth, 1 ) );
		DrawLine( os::Point( 0, vHeight ), os::Point( vWidth, vHeight ) );
	}
};

static os::ImageButton* AddButton( os::LayoutNode* pcNode, os::Resources* pcResources, const os::String& zName, int nMessage )
{
	os::ImageButton* pcButton = new os::ImageButton( os::Rect(), zName, "", new os::Message( nMessage ),
										LoadPicture( pcResources, ( zName + ".png" ).c_str() ),
										os::ImageButton::IB_TEXT_BOTTOM, true, false, true );
	pcNode->AddChild( pcButton, 0.0f );
	return( pcButton );
}

MainWindow::MainWindow( const os::String& zPath ) : os::Window( os::Rect( 0, 0, 500, 400 ), "main_wnd", MSG_MAINWND_TITLE )
{
	CenterInScreen();
	
	/* Create toolbar */
	os::Resources cResources( os::this_image() );
	os::Rect cFrame = GetBounds();
	cFrame.bottom = 40;
	BrowserBar* pcToolBar = new BrowserBar( cFrame );
	os::HLayoutNode* pcNode = new os::HLayoutNode( "h_root" );
	pcNode->SetBorders( os::Rect( 0, 4, 5, 4 ) );
	pcNode->AddChild( new os::ImageButton( os::Rect(), "breaker", "", NULL, LoadPicture( &cResources, "breaker.png" ),
										os::ImageButton::IB_TEXT_BOTTOM, false, false, false ), 0.0f );
	m_pcBackButton = AddButton( pcNode, &cResources, "back", M_BACK );
	m_pcBackButton->SetEnable( false );
	AddButton( pcNode, &cResources, "up", M_UP );
	AddButton( pcNode, &cResources, "reload", M_RELOAD );
	AddButton( pcNode, &cResources, "home", M_HOME );
	pcNode->AddChild( new os::HLayoutSpacer( "" ) );
	
	/* Create popupmenu */
	os::Menu* pcMenu = new os::Menu( os::Rect(), "", os::ITEMS_IN_COLUMN );
	pcMenu->AddItem( MSG_MENU_VIEW_ICONS, new os::Message( M_VIEW_ICONS ) );
	pcMenu->AddItem( MSG_MENU_VIEW_LIST, new os::Message( M_VIEW_LIST ) );
	pcMenu->AddItem( MSG_MENU_VIEW_DETAILS, new os::Message( M_VIEW_DETAILS ) );
	pcMenu->AddItem( new os::MenuSeparator() );
	pcMenu->AddItem( MSG_MENU_VIEW_SAVE, new os::Message( M_SAVE_WINDOW ) );
	pcMenu->AddItem( MSG_MENU_VIEW_SAVE_DEFAULT, new os::Message( M_SAVE_DEFAULT ) );
	pcMenu->SetTargetForItems( this );
	pcNode->AddChild( new os::PopupMenu( os::Rect(), "view", MSG_MENU_VIEW, pcMenu, LoadPicture( &cResources, "view.png" ) ) );
	pcToolBar->SetRoot( pcNode );
	
	/* Create icon view. It tells which directory is to be shown, and this
	   window shows it with the style that it has. */
	cFrame.top = cFrame.bottom + 1;
	cFrame.bottom = GetBounds().bottom;
	m_pcView = new os::IconDirectoryView( cFrame, zPath, os::CF_FOLLOW_ALL );
	m_pcView->SetDirectoryLocked( true );

	AddChild( pcToolBar );
	AddChild( m_pcView );
	m_pcView->MakeFocus();	
	AddShortcut( os::ShortcutKey( (uint32_t)os::VK_BACKSPACE ), new os::Message( M_UP ) );
	
	/* Load default folder style & window position; this will be overridden later by folder-specific settings, if any */
	LoadDefault();
	LoadPosition( zPath );
	ShowDirectory( zPath );
}

/* Shows another directory, with the style that was saved for it */
void MainWindow::ShowDirectory( const os::String& zPath )
{
	int32_t nStyle;
	os::FSNode cNode;

	m_pcView->Clear();
	/* not to be told of it, as we know: shown later, that would lead back here
	   after the next directory */
	m_pcView->SetDirChangeMsg( NULL );
	m_pcView->SetPath( zPath );
	m_pcView->SetDirChangeMsg( new os::Message( M_CHANGE_DIR ) );
	SetTitle( zPath );
	os::Image* pcIcon = m_pcView->GetDirIcon();
	if( os::BitmapImage* pcImage = dynamic_cast<os::BitmapImage*>( pcIcon ) )
	{
		SetIcon( pcImage->LockBitmap() );
		pcImage->UnlockBitmap();
	}
	delete( pcIcon );
	if( cNode.SetTo( zPath ) >= 0 &&
		cNode.ReadAttr( "os::WindowStyle", ATTR_TYPE_INT32, &nStyle, 0, sizeof( nStyle ) ) == sizeof( nStyle ) &&
		nStyle >= os::IconView::VIEW_ICONS && nStyle <= os::IconView::VIEW_DETAILS )
		m_pcView->SetView( (os::IconView::view_type)nStyle );
	m_pcView->ReRead();
	m_pcBackButton->SetEnable( !m_cBackStack.empty() );
}

/* Goes to another directory, from which the user can go back */
void MainWindow::ChangeDirectory( const os::String& zPath )
{
	os::String zOld = m_pcView->GetPath();

	if( zPath == zOld )
		return;
	m_cBackStack.push( zOld );
	ShowDirectory( zPath );
}

/* Puts the window where it was when the directory was saved, if that is on
   the screen */
void MainWindow::LoadPosition( const os::String& zPath )
{
	char zPosition[255] = "";
	os::FSNode cNode;
	os::Rect cFrame;

	if( cNode.SetTo( zPath ) < 0 ||
		cNode.ReadAttr( "os::WindowPosition", ATTR_TYPE_STRING, zPosition, 0, sizeof( zPosition ) - 1 ) <= 0 )
		return;
	if( sscanf( zPosition, "%f %f %f %f", &cFrame.left, &cFrame.top, &cFrame.right, &cFrame.bottom ) == 4 )
		PutWindow( cFrame );
}

/* Moves the window to a frame that was saved, perhaps for another screen */
void MainWindow::PutWindow( os::Rect cFrame )
{
	os::Point cScreen( os::Desktop().GetResolution() );

	if( cFrame.Width() < 100 || cFrame.Height() < 100 )
		return;
	if( cFrame.left < 0 || cFrame.top < 0 || cFrame.left > cScreen.x - 50 || cFrame.top > cScreen.y - 50 )
		return;
	SetFrame( cFrame );
}

/* Saves the window size and style with the directory */
void MainWindow::SaveWindow()
{
	char zPosition[255];
	os::Rect cFrame = GetFrame();
	int32_t nStyle = m_pcView->GetView();
	os::FSNode cNode;
	
	snprintf( zPosition, sizeof( zPosition ), "%f %f %f %f", cFrame.left, cFrame.top, cFrame.right, cFrame.bottom );
	if( cNode.SetTo( m_pcView->GetPath() ) < 0 ||
		cNode.WriteAttr( "os::WindowPosition", O_TRUNC, ATTR_TYPE_STRING, zPosition, 0, strlen( zPosition ) ) < 0 ||
		cNode.WriteAttr( "os::WindowStyle", O_TRUNC, ATTR_TYPE_INT32, &nStyle, 0, sizeof( nStyle ) ) < 0 )
	{
		os::String zText;
		zText.Format( MSG_ERROR_SAVE.c_str(), m_pcView->GetPath().c_str(), strerror( errno ) );
		os::Alert* pcAlert = new os::Alert( MSG_MAINWND_TITLE, zText, os::Alert::ALERT_WARNING, 0, MSG_ERROR_CLOSE.c_str(), NULL );
		pcAlert->Go( new os::Invoker( 0 ) );
	}
}

void MainWindow::LoadDefault()
{
	os::Settings cSettings;
	cSettings.Load();
	int32_t nStyle = cSettings.GetInt32( "default_style", os::IconView::VIEW_ICONS );
	if( nStyle < os::IconView::VIEW_ICONS || nStyle > os::IconView::VIEW_DETAILS )
		nStyle = os::IconView::VIEW_ICONS;
	m_pcView->SetView( (os::IconView::view_type)nStyle );
	os::Rect cFrame = cSettings.GetRect( "default_window_position", GetFrame() );
	int32_t nOffset = cSettings.GetInt32( "last_offset", -1 );   /* An offset so that new windows don't cover previous windows */
	nOffset = (nOffset + 1) % 5;
	cSettings.SetInt32( "last_offset", nOffset );   /* Increment the offset & save it */
	cSettings.Save();
	PutWindow( cFrame + os::Point( 20 * nOffset, 20 * nOffset ) );
}

void MainWindow::SaveDefault()
{
	/* Save the window style & position to the settings file as the default */
	os::Settings cSettings;
	cSettings.Load();
	cSettings.SetInt32( "default_style", m_pcView->GetView() );
	cSettings.SetRect( "default_window_position", GetFrame() );
	cSettings.SetInt32( "last_offset", -1 );   /* The next window opens there */
	cSettings.Save();
}

void MainWindow::SetStyle( os::IconView::view_type eStyle )
{
	m_pcView->SetView( eStyle );
	m_pcView->ReRead();  /* ReRead after view change to ensure that correct-sized icons are used */
}

void MainWindow::HandleMessage( os::Message* pcMessage )
{
	switch( pcMessage->GetCode() )
	{
		case M_CHANGE_DIR:
		{
			os::String zPath;
			if( pcMessage->FindString( "file/path", &zPath ) == 0 )
				ChangeDirectory( zPath );
			break;
		}
		case M_BACK:
		{
			if( !m_cBackStack.empty() )
			{
				os::String zPath = m_cBackStack.top();
				m_cBackStack.pop();
				ShowDirectory( zPath );
			}
			break;
		}
		case M_UP:
		{
			ChangeDirectory( os::Path( m_pcView->GetPath() ).GetDir().GetPath() );
			break;
		}
		case M_HOME:
		{
			const char* pzHome = getenv( "HOME" );
			ChangeDirectory( pzHome != NULL ? pzHome : "/" );
			break;
		}
		case M_RELOAD:
		{
			m_pcView->ReRead();
			break;
		}
		case M_VIEW_ICONS:
		{
			SetStyle( os::IconView::VIEW_ICONS );
			break;
		}
		case M_VIEW_LIST:
		{
			SetStyle( os::IconView::VIEW_LIST );
			break;
		}
		case M_VIEW_DETAILS:
		{
			SetStyle( os::IconView::VIEW_DETAILS );
			break;
		}
		case M_SAVE_WINDOW:
		{
			SaveWindow();
			break;
		}
		case M_SAVE_DEFAULT:
		{
			SaveDefault();
			break;
		}
		default:
			os::Window::HandleMessage( pcMessage );
	}
}

bool MainWindow::OkToQuit()
{
	/* not while files are copied or moved */
	if( m_pcView->JobsPending() )
		return( false );
	os::Application::GetInstance()->PostMessage( os::M_QUIT );
	return( true );
}
