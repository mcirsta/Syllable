#include <algorithm>
#include <gui/image.h>
#include <util/application.h>
#include <util/resources.h>

#include "mainwindow.h"
#include "resources/Settings.h"

/* The entries in the list. The names are for the command line, "Settings
   keyboard", and the pictures are resources. */
static const struct
{
	const char* pzName;
	const char* pzPicture;
	int nTitle;
	Page* (*pCreate)();
} g_asEntries[] = {
	{ "appearance", "icons/appearance.png", ID_MSG_APPEARANCE, CreateAppearancePage },
	{ "datetime", "icons/datetime.png", ID_MSG_DATETIME, CreateDateTimePage },
	{ "desktop", "icons/desktop.png", ID_MSG_DESKTOP, CreateDesktopPage },
	{ "dock", "icons/dock.png", ID_MSG_DOCK, CreateDockPage },
	{ "filetypes", "icons/filetypes.png", ID_MSG_FILETYPES, CreateFileTypesPage },
	{ "font", "icons/font.png", ID_MSG_FONT, CreateFontPage },
	{ "keyboard", "icons/keyboard.png", ID_MSG_KEYBOARD, CreateKeyboardPage },
	{ "language", "icons/language.png", ID_MSG_LANGUAGE, CreateLanguagePage },
	{ "mouse", "icons/mouse.png", ID_MSG_MOUSE, CreateMousePage },
	{ "network", "icons/network.png", ID_MSG_NETWORK, CreateNetworkPage },
	{ "screen", "icons/screen.png", ID_MSG_SCREEN, CreateScreenPage },
	{ "users", "icons/users.png", ID_MSG_USERS, CreateUsersPage },
};
static const int NUM_ENTRIES = sizeof( g_asEntries ) / sizeof( g_asEntries[0] );

static os::String EntryTitle( int nEntry )
{
	return( os::Application::GetInstance()->GetCatalog()->GetString( g_asEntries[nEntry].nTitle ) );
}

/* The picture of an entry, smaller than it is in the program */
static os::Image* LoadPicture( os::Resources* pcResources, const char* pzName )
{
	os::ResStream* pcStream = pcResources->GetResourceStream( pzName );
	os::BitmapImage cPicture( pcStream );
	delete( pcStream );
	return( new os::BitmapImage( cPicture, os::Point( 32, 32 ) ) );
}

MainWindow::MainWindow( const os::String& zPage ) : os::Window( os::Rect( 0, 0, 619, 459 ), "settings_wnd", MSG_TITLE )
{
	m_apcPages.resize( NUM_ENTRIES );
	m_nPage = -1;
	SetSizeLimits( os::Point( 520, 400 ), os::Point( 4096, 4096 ) );
	CenterInScreen();

	/* The entries */
	os::Resources cResources( os::this_image() );
	os::Rect cFrame = GetBounds();
	cFrame.right = 159;
	m_pcEntries = new os::IconView( cFrame, "entries", os::CF_FOLLOW_LEFT | os::CF_FOLLOW_TOP | os::CF_FOLLOW_BOTTOM );
	m_pcEntries->SetView( os::IconView::VIEW_DETAILS );
	m_pcEntries->SetAutoSort( false );
	m_pcEntries->SetMultiSelect( false );
	AddChild( m_pcEntries );
	int nFirst = 0;
	for( int i = 0; i < NUM_ENTRIES; i++ )
	{
		m_pcEntries->AddIconString( m_pcEntries->AddIcon( LoadPicture( &cResources, g_asEntries[i].pzPicture ), new os::IconData() ),
									EntryTitle( i ) );
		if( zPage == g_asEntries[i].pzName )
			nFirst = i;
	}
	m_pcEntries->Layout();

	/* The buttons, the same ones for all pages */
	cFrame = GetBounds();
	cFrame.left = 160;
	cFrame.top = cFrame.bottom - 39;
	os::LayoutView* pcButtons = new os::LayoutView( cFrame, "buttons", NULL,
									os::CF_FOLLOW_LEFT | os::CF_FOLLOW_RIGHT | os::CF_FOLLOW_BOTTOM );
	os::HLayoutNode* pcNode = new os::HLayoutNode( "buttons_node" );
	pcNode->SetBorders( os::Rect( 10, 5, 10, 10 ) );
	m_pcApply = new os::Button( os::Rect(), "apply", MSG_BUTTON_APPLY, new os::Message( M_APPLY ) );
	m_pcUndo = new os::Button( os::Rect(), "undo", MSG_BUTTON_UNDO, new os::Message( M_UNDO ) );
	m_pcDefault = new os::Button( os::Rect(), "default", MSG_BUTTON_DEFAULT, new os::Message( M_DEFAULT ) );
	pcNode->AddChild( new os::HLayoutSpacer( "" ) );
	pcNode->AddChild( m_pcApply, 0.0f );
	pcNode->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	pcNode->AddChild( m_pcUndo, 0.0f );
	pcNode->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	pcNode->AddChild( m_pcDefault, 0.0f );
	pcNode->SameWidth( "default", "undo", "apply", NULL );
	pcButtons->SetRoot( pcNode );
	AddChild( pcButtons );
	SetDefaultButton( m_pcApply );

	/* The page */
	cFrame.bottom = cFrame.top - 1;
	cFrame.top = 0;
	m_pcPlace = new os::View( cFrame, "place", os::CF_FOLLOW_ALL );
	AddChild( m_pcPlace );

	/* With the keyboard: the entries, the page, the buttons */
	m_pcEntries->SetTabOrder( 0 );
	m_pcDefault->SetTabOrder( 1000 );
	m_pcUndo->SetTabOrder( 1001 );
	m_pcApply->SetTabOrder( 1002 );

	os::BitmapImage cIcon;
	os::ResStream* pcStream = cResources.GetResourceStream( "icon48x48.png" );
	cIcon.Load( pcStream );
	delete( pcStream );
	SetIcon( cIcon.LockBitmap() );
	cIcon.UnlockBitmap();

	m_pcEntries->SetSelChangeMsg( new os::Message( M_ENTRY ) );
	m_pcEntries->SetIconSelected( nFirst, true );
	m_pcEntries->MakeFocus();
	ShowPage( nFirst );
}

void MainWindow::ShowPage( int nPage )
{
	if( nPage == m_nPage )
		return;
	/* A hidden page still gets its messages, and what was changed in it but not
	   applied stays */
	if( m_nPage >= 0 )
	{
		m_apcPages[m_nPage]->Show( false );
		m_apcPages[m_nPage]->Shown( false );
	}
	m_nPage = nPage;
	if( m_apcPages[nPage] != NULL )
	{
		m_apcPages[nPage]->Show( true );
		m_apcPages[nPage]->Shown( true );
	}
	else
	{
		m_apcPages[nPage] = g_asEntries[nPage].pCreate();
		m_apcPages[nPage]->SetFrame( m_pcPlace->GetBounds() );
		m_pcPlace->AddChild( m_apcPages[nPage] );
		m_apcPages[nPage]->Undo();
	}
	for( os::Button* pcButton : { m_pcApply, m_pcUndo, m_pcDefault } )
		pcButton->SetEnable( m_apcPages[nPage]->HasButtons() );
	SetTitle( EntryTitle( nPage ) + " - " + MSG_TITLE );
}

void MainWindow::HandleMessage( os::Message* pcMessage )
{
	switch( pcMessage->GetCode() )
	{
		case M_ENTRY:
		{
			for( uint i = 0; i < m_pcEntries->GetIconCount(); i++ )
				if( m_pcEntries->GetIconSelected( i ) )
				{
					ShowPage( i );
					return;
				}
			/* There is always a page */
			m_pcEntries->SetIconSelected( m_nPage, true );
			break;
		}
		case M_APPLY:
			m_apcPages[m_nPage]->Apply();
			break;
		case M_UNDO:
			m_apcPages[m_nPage]->Undo();
			break;
		case M_DEFAULT:
			m_apcPages[m_nPage]->Default();
			break;
		default:
			os::Window::HandleMessage( pcMessage );
	}
}

bool MainWindow::OkToQuit()
{
	os::Application::GetInstance()->PostMessage( os::M_QUIT );
	return( true );
}
