//  AView (C)opyright 2005 Kristian Van Der Vliet
//
// This is free software; you can redistribute it and/or modify it
// under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful, but
// WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
// See the GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.

#include <algorithm>

#include <gui/desktop.h>
#include <gui/requesters.h>
#include <storage/file.h>
#include <storage/path.h>
#include <util/application.h>
#include <util/resources.h>
#include <util/settings.h>

#include "appwindow.h"
#include "messages.h"

#include "resources/AView.h"

// The sizes of the menu, in percent
static const int g_anZooms[] = { 10, 25, 50, 75, 100, 150, 200, 400 };

// A picture of the program
static BitmapImage *LoadPicture( const String &cName )
{
	Resources cResources( this_image() );
	ResStream *pcStream = cResources.GetResourceStream( cName );
	BitmapImage *pcImage = new BitmapImage( pcStream );
	delete( pcStream );

	return pcImage;
}

AViewWindow::AViewWindow( const Rect &cFrame, bool bFitToImage, bool bFitToWindow, const std::vector<String> &cFiles ) : Window( cFrame, "aview_ng", MSG_MAINWND_TITLE )
{
	m_bFitToImage = bFitToImage && !bFitToWindow;
	m_bFitToWindow = bFitToWindow;
	m_nZoom = 100;
	m_pcLoadRequester = NULL;

	// Menus
	Menu *pcMenuBar = new Menu( Rect( 0, 0, GetBounds().Width(), 18 ), "main_menu", ITEMS_IN_ROW, CF_FOLLOW_LEFT | CF_FOLLOW_RIGHT | CF_FOLLOW_TOP );
	Menu *pcApplicationMenu = new Menu( Rect(), MSG_MAINWND_MENU_APPLICATION, ITEMS_IN_COLUMN );
	pcApplicationMenu->AddItem( MSG_MAINWND_MENU_APPLICATION_QUIT, new Message( M_QUIT ), "CTRL+Q" );
	pcApplicationMenu->AddItem( new MenuSeparator() );
	pcApplicationMenu->AddItem( MSG_MAINWND_MENU_APPLICATION_ABOUT, new Message( ID_APP_ABOUT ) );
	pcMenuBar->AddItem( pcApplicationMenu );

	Menu *pcFileMenu = new Menu( Rect(), MSG_MAINWND_MENU_FILE, ITEMS_IN_COLUMN );
	pcFileMenu->AddItem( MSG_MAINWND_MENU_FILE_OPEN, new Message( ID_FILE_OPEN ), "CTRL+O" );
	pcMenuBar->AddItem( pcFileMenu );

	Menu *pcViewMenu = new Menu( Rect(), MSG_MAINWND_MENU_VIEW, ITEMS_IN_COLUMN );
	m_pcFitImageItem = new CheckMenu( MSG_MAINWND_MENU_VIEW_FITTOIMAGE, new Message( ID_VIEW_FITTOIMG ), m_bFitToImage );
	pcViewMenu->AddItem( m_pcFitImageItem );
	m_pcFitWindowItem = new CheckMenu( MSG_MAINWND_MENU_VIEW_FITTOWINDOW, new Message( ID_VIEW_FITTOWND ), m_bFitToWindow );
	pcViewMenu->AddItem( m_pcFitWindowItem );
	pcViewMenu->AddItem( new MenuSeparator() );
	m_pcPrevItem = new MenuItem( MSG_MAINWND_MENU_VIEW_PREVIOUS, new Message( ID_VIEW_PREV ) );
	pcViewMenu->AddItem( m_pcPrevItem );
	m_pcNextItem = new MenuItem( MSG_MAINWND_MENU_VIEW_NEXT, new Message( ID_VIEW_NEXT ) );
	pcViewMenu->AddItem( m_pcNextItem );
	pcViewMenu->AddItem( new MenuSeparator() );
	m_pcFirstItem = new MenuItem( MSG_MAINWND_MENU_VIEW_FIRST, new Message( ID_VIEW_FIRST ) );
	pcViewMenu->AddItem( m_pcFirstItem );
	m_pcLastItem = new MenuItem( MSG_MAINWND_MENU_VIEW_LAST, new Message( ID_VIEW_LAST ) );
	pcViewMenu->AddItem( m_pcLastItem );
	pcMenuBar->AddItem( pcViewMenu );

	const String acZooms[] = { MSG_MAINWND_MENU_RESIZE_10, MSG_MAINWND_MENU_RESIZE_25, MSG_MAINWND_MENU_RESIZE_50, MSG_MAINWND_MENU_RESIZE_75,
		MSG_MAINWND_MENU_RESIZE_100, MSG_MAINWND_MENU_RESIZE_150, MSG_MAINWND_MENU_RESIZE_200, MSG_MAINWND_MENU_RESIZE_400 };
	Menu *pcZoomMenu = new Menu( Rect(), MSG_MAINWND_MENU_RESIZE, ITEMS_IN_COLUMN );
	for( size_t i = 0; i < std::size( g_anZooms ); i++ )
	{
		Message *pcMessage = new Message( ID_ZOOM );
		pcMessage->AddInt32( "zoom", g_anZooms[i] );
		m_cZoomItems.push_back( new CheckMenu( acZooms[i], pcMessage ) );
		pcZoomMenu->AddItem( m_cZoomItems.back() );
	}
	pcMenuBar->AddItem( pcZoomMenu );

	float vTop = pcMenuBar->GetPreferredSize( true ).y - 1;
	pcMenuBar->SetFrame( Rect( 0, 0, GetBounds().Width(), vTop ) );
	pcMenuBar->SetTargetForItems( this );
	AddChild( pcMenuBar );

	// Toolbar and Toolbar buttons
	ToolBar *pcToolBar = new ToolBar( Rect( 0, vTop + 1, GetBounds().Width(), vTop + AW_TOOLBAR_HEIGHT ), "aview_ng_toolbar", CF_FOLLOW_LEFT | CF_FOLLOW_RIGHT | CF_FOLLOW_TOP );
	AddButton( pcToolBar, "open", MSG_MAINWND_MENU_FILE_OPEN, ID_FILE_OPEN, "icons/fileopen.png" );
	pcToolBar->AddSeparator( "aview_ng_separator" );
	m_pcFirstButton = AddButton( pcToolBar, "first", MSG_MAINWND_MENU_VIEW_FIRST, ID_VIEW_FIRST, "icons/first.png" );
	m_pcPrevButton = AddButton( pcToolBar, "previous", MSG_MAINWND_MENU_VIEW_PREVIOUS, ID_VIEW_PREV, "icons/previous.png" );
	m_pcNextButton = AddButton( pcToolBar, "next", MSG_MAINWND_MENU_VIEW_NEXT, ID_VIEW_NEXT, "icons/next.png" );
	m_pcLastButton = AddButton( pcToolBar, "last", MSG_MAINWND_MENU_VIEW_LAST, ID_VIEW_LAST, "icons/last.png" );
	AddChild( pcToolBar );
	vTop += AW_TOOLBAR_HEIGHT + 1;

	// Image View
	float vBottom = GetBounds().Height() - AW_STATUSBAR_HEIGHT;
	m_pcIView = new IView( Rect( 0, vTop, GetBounds().Width(), vBottom ), "aview_ng_iview" );
	AddChild( m_pcIView );
	SetFocusChild( m_pcIView );
	SetDefaultWheelView( m_pcIView );

	// Status bar
	m_pcStatusBar = new StatusBar( Rect( 0, vBottom + 1, GetBounds().Width(), GetBounds().Height() ), "status_bar", CF_FOLLOW_LEFT | CF_FOLLOW_RIGHT | CF_FOLLOW_BOTTOM );
	m_pcStatusBar->AddPanel( "count", "", 10, StatusPanel::F_FIXED );
	m_pcStatusBar->AddPanel( "file", "" );
	AddChild( m_pcStatusBar );

	// Set a Dock icon
	BitmapImage *pcIcon = LoadPicture( "icon48x48.png" );
	SetIcon( pcIcon->LockBitmap() );
	pcIcon->UnlockBitmap();
	delete( pcIcon );

	// Ensure the window isn't resized out of sight
	SetSizeLimits( Point( AW_MIN_WIDTH, AW_MIN_HEIGHT ), Point( 4096, 4096 ) );

	SetZoom();
	ShowFiles( cFiles );
}

ImageButton *AViewWindow::AddButton( ToolBar *pcToolBar, const String &cName, const String &cText, int nMessage, const String &cPicture )
{
	ImageButton *pcButton = new ImageButton( Rect(), cName, cText, new Message( nMessage ), LoadPicture( cPicture ), ImageButton::IB_TEXT_BOTTOM, true, true, true );
	pcToolBar->AddChild( pcButton, ToolBar::TB_FIXED_WIDTH );
	return pcButton;
}

void AViewWindow::HandleMessage( Message *pcMessage )
{
	switch( pcMessage->GetCode() )
	{
		case ID_APP_ABOUT:
		{
			static BitmapImage *pcIcon = LoadPicture( "icon48x48.png" );
			Alert *pcAbout = new Alert( MSG_ABOUTWND_TITLE, MSG_ABOUTWND_TEXT, pcIcon->LockBitmap(), 0, MSG_ABOUTWND_OK.c_str(), NULL );
			pcAbout->CenterInWindow( this );
			pcAbout->Go( new Invoker( 0 ) );
			break;
		}

		case ID_FILE_OPEN:
		{
			if( m_pcLoadRequester == NULL )
				m_pcLoadRequester = new FileRequester( FileRequester::LOAD_REQ, new Messenger( this ) );
			if( !m_pcLoadRequester->IsVisible() )
				m_pcLoadRequester->Show();
			m_pcLoadRequester->MakeFocus();
			break;
		}

		case M_LOAD_REQUESTED:
		{
			std::vector<String> cFiles;
			String cFile;

			for( int i = 0; pcMessage->FindString( "file/path", &cFile, i ) == 0; i++ )
				cFiles.push_back( cFile );
			if( !cFiles.empty() )
				ShowFiles( cFiles );
			break;
		}

		case ID_VIEW_FITTOIMG:
		{
			pcMessage->FindBool( "status", &m_bFitToImage );
			if( m_bFitToImage )
				m_bFitToWindow = false;
			SetZoom();
			break;
		}

		case ID_VIEW_FITTOWND:
		{
			pcMessage->FindBool( "status", &m_bFitToWindow );
			if( m_bFitToWindow )
				m_bFitToImage = false;
			SetZoom();
			break;
		}

		case ID_ZOOM:
		{
			pcMessage->FindInt( "zoom", &m_nZoom );
			m_bFitToWindow = false;
			SetZoom();
			break;
		}

		case ID_VIEW_PREV:
		{
			if( m_nCurrent > 0 )
				ShowFile( m_nCurrent - 1 );
			break;
		}

		case ID_VIEW_NEXT:
		{
			if( m_nCurrent + 1 < m_cFiles.size() )
				ShowFile( m_nCurrent + 1 );
			break;
		}

		case ID_VIEW_FIRST:
		{
			if( !m_cFiles.empty() )
				ShowFile( 0 );
			break;
		}

		case ID_VIEW_LAST:
		{
			if( !m_cFiles.empty() )
				ShowFile( m_cFiles.size() - 1 );
			break;
		}

		default:
			Window::HandleMessage( pcMessage );
	}
}

bool AViewWindow::OkToQuit( void )
{
	// Save application settings
	Settings cSettings;

	cSettings.AddRect( "window_position", GetFrame() );
	cSettings.AddBool( "fit_to_image", m_bFitToImage );
	cSettings.AddBool( "fit_to_window", m_bFitToWindow );

	cSettings.Save();

	// Instruct the application to quit
	Application::GetInstance()->PostMessage( M_QUIT );
	return true;
}

// Shows the first one of these files, if there is any, and has the others ready
void AViewWindow::ShowFiles( const std::vector<String> &cFiles )
{
	m_cFiles = cFiles;
	m_nCurrent = 0;
	if( m_cFiles.empty() )
		UpdateNav();
	else
		ShowFile( 0 );
}

void AViewWindow::ShowFile( size_t nIndex )
{
	String cPath = m_cFiles[nIndex];
	String cText = cPath;
	BitmapImage *pcImage = NULL;

	m_nCurrent = nIndex;
	try
	{
		File cFile( cPath );
		pcImage = new BitmapImage( &cFile );
	}
	catch( std::exception & )
	{
	}
	if( pcImage != NULL && !pcImage->IsValid() )
	{
		delete( pcImage );
		pcImage = NULL;
	}
	if( pcImage == NULL )
		cText.Format( MSG_STATUSBAR_ERROR.c_str(), cPath.c_str() );

	m_pcIView->SetImage( pcImage );
	FitWindow();

	m_pcStatusBar->SetText( "file", cText );
	cText.Format( MSG_STATUSBAR_OF.c_str(), ( int )m_nCurrent + 1, ( int )m_cFiles.size() );
	m_pcStatusBar->SetText( "count", cText );
	SetTitle( String( Path( cPath ).GetLeaf() ) + " - " + MSG_MAINWND_TITLE );
	UpdateNav();
	// a button that was used has it now
	m_pcIView->MakeFocus();
}

// Enables what leads to another file
void AViewWindow::UpdateNav( void )
{
	bool bPrev = m_nCurrent > 0;
	bool bNext = m_nCurrent + 1 < m_cFiles.size();

	m_pcFirstButton->SetEnable( bPrev );
	m_pcPrevButton->SetEnable( bPrev );
	m_pcFirstItem->SetEnable( bPrev );
	m_pcPrevItem->SetEnable( bPrev );

	m_pcNextButton->SetEnable( bNext );
	m_pcLastButton->SetEnable( bNext );
	m_pcNextItem->SetEnable( bNext );
	m_pcLastItem->SetEnable( bNext );
}

// Shows the picture with the size that was chosen, and that in the menus
void AViewWindow::SetZoom( void )
{
	m_pcFitImageItem->SetChecked( m_bFitToImage );
	m_pcFitWindowItem->SetChecked( m_bFitToWindow );
	for( size_t i = 0; i < m_cZoomItems.size(); i++ )
		m_cZoomItems[i]->SetChecked( !m_bFitToWindow && g_anZooms[i] == m_nZoom );

	m_pcIView->SetZoom( m_bFitToWindow ? 0 : m_nZoom );
	FitWindow();
}

// Gives the window the size of the picture, if that is wanted, as far as
// there is room for it on the screen
void AViewWindow::FitWindow( void )
{
	Point cSize = m_pcIView->GetPictureSize();

	if( !m_bFitToImage || cSize.x == 0 )
		return;

	Rect cFrame = GetFrame();
	Rect cView = m_pcIView->GetFrame();
	Point cRoom = Point( Desktop().GetResolution() ) - cFrame.LeftTop() - Point( 10, 10 );

	cSize.x += cFrame.Width() - cView.Width() - 1;
	cSize.y += cFrame.Height() - cView.Height() - 1;
	// one scroll bar takes room from the other direction
	if( cSize.x > cRoom.x )
		cSize.y += IV_SCROLL_HEIGHT;
	if( cSize.y > cRoom.y )
		cSize.x += IV_SCROLL_WIDTH;
	ResizeTo( Point( std::max<float>( AW_MIN_WIDTH, std::min( cSize.x, cRoom.x ) ), std::max<float>( AW_MIN_HEIGHT, std::min( cSize.y, cRoom.y ) ) ) );
}
