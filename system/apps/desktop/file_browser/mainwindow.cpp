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
#include <gui/menu.h>
#include <gui/requesters.h>
#include <gui/toolbar.h>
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

MainWindow::MainWindow( const os::String& zPath ) : os::Window( os::Rect( 0, 0, 499, 399 ), "main_wnd", MSG_MAINWND_TITLE )
{
	CenterInScreen();
	
	/* Create toolbar */
	os::Resources cResources( os::this_image() );
	os::Rect cFrame = GetBounds();
	cFrame.bottom = 40;
	os::ToolBar* pcToolBar = new os::ToolBar( cFrame, "toolbar", os::CF_FOLLOW_LEFT | os::CF_FOLLOW_TOP | os::CF_FOLLOW_RIGHT );
	m_pcBackButton = new os::ImageButton( os::Rect(), "back", "", new os::Message( M_BACK ), LoadPicture( &cResources, "back.png" ),
										os::ImageButton::IB_TEXT_BOTTOM, true, false, true );
	m_pcBackButton->SetEnable( false );
	pcToolBar->AddChild( m_pcBackButton, os::ToolBar::TB_FIXED_WIDTH );
	pcToolBar->AddButton( "up", "", LoadPicture( &cResources, "up.png" ), new os::Message( M_UP ) );
	pcToolBar->AddButton( "reload", "", LoadPicture( &cResources, "reload.png" ), new os::Message( M_RELOAD ) );
	pcToolBar->AddButton( "home", "", LoadPicture( &cResources, "home.png" ), new os::Message( M_HOME ) );
	pcToolBar->AddSeparator( "separator" );
	
	/* Create popupmenu */
	os::Menu* pcMenu = new os::Menu( os::Rect(), "", os::ITEMS_IN_COLUMN );
	pcMenu->AddItem( MSG_MENU_VIEW_ICONS, new os::Message( M_VIEW_ICONS ) );
	pcMenu->AddItem( MSG_MENU_VIEW_LIST, new os::Message( M_VIEW_LIST ) );
	pcMenu->AddItem( MSG_MENU_VIEW_DETAILS, new os::Message( M_VIEW_DETAILS ) );
	pcMenu->AddItem( new os::MenuSeparator() );
	pcMenu->AddItem( MSG_MENU_VIEW_SAVE, new os::Message( M_SAVE_WINDOW ) );
	pcMenu->AddItem( MSG_MENU_VIEW_SAVE_DEFAULT, new os::Message( M_SAVE_DEFAULT ) );
	pcMenu->SetTargetForItems( this );
	pcToolBar->AddPopupMenu( "view", MSG_MENU_VIEW, LoadPicture( &cResources, "view.png" ), pcMenu );
	
	/* Create icon view. It tells which directory is to be shown, and this
	   window shows it with the style that it has. */
	cFrame.top = cFrame.bottom + 1;
	cFrame.bottom = GetBounds().bottom;
	m_pcView = new os::IconDirectoryView( cFrame, zPath, os::CF_FOLLOW_ALL );
	m_pcView->SetDirectoryLocked( true );

	AddChild( pcToolBar );
	AddChild( m_pcView );
	m_pcView->MakeFocus();	
	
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
