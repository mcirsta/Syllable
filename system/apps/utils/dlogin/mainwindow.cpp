#include <shadow.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <gui/requesters.h>

#include "application.h"
#include "keymap.h"
#include "loginimageview.h"
#include "loginview.h"
#include "mainwindow.h"
#include "messages.h"
#include "shutdown.h"
#include "resources/dlogin.h"

using namespace os;

enum { TIME_TIMER = 1 };

/* Whether it is the user's password. Without one in /etc/shadow the empty one
   is right. */
static bool CheckPassword( const String& zUser, const String& zPassword )
{
	struct spwd* psUser = getspnam( zUser.c_str() );
	if( psUser == NULL )
		return( false );
	if( psUser->sp_pwdp[0] == '\0' )
		return( zPassword == "" );
	const char* pzHash = crypt( zPassword.c_str(), psUser->sp_pwdp );
	return( pzHash != NULL && strcmp( pzHash, psUser->sp_pwdp ) == 0 );
}

MainWindow::MainWindow( const Rect& cRect, App* pcApp, AppSettings* pcSettings )
	: Window( cRect, "login_window", MSG_MAINWND_TITLE, WND_NO_BORDER | WND_BACKMOST, ALL_DESKTOPS )
{
	m_pcApp = pcApp;
	m_pcSettings = pcSettings;

	m_pcImageView = new LoginImageView( GetBounds() );
	m_pcLoginView = new LoginView( GetLoginFrame( GetBounds().Size() ), this, pcSettings );
	AddChild( m_pcImageView );
	AddChild( m_pcLoginView );
	m_pcLoginView->SelectFirstUser();
	ShowTime();
}

/* In the middle of the screen */
Rect MainWindow::GetLoginFrame( const Point& cScreen )
{
	Point cMiddle( floorf( cScreen.x / 2 ), floorf( cScreen.y / 2 ) );
	return( Rect( cMiddle.x - 200, cMiddle.y - 85, cMiddle.x + 200, cMiddle.y + 85 ) );
}

void MainWindow::ScreenModeChanged( const IPoint& cRes, color_space eSpace )
{
	ResizeTo( Point( cRes.x - 1, cRes.y - 1 ) );
	m_pcImageView->SetFrame( GetBounds() );
	m_pcImageView->Invalidate();
	m_pcLoginView->SetFrame( GetLoginFrame( GetBounds().Size() ) );
	Flush();
}

/* Shows the time and comes back when the next minute begins */
void MainWindow::ShowTime()
{
	struct timespec sNow;

	clock_gettime( CLOCK_REALTIME, &sNow );
	m_pcLoginView->SetTime( sNow.tv_sec );
	AddTimer( this, TIME_TIMER, ( 60 - sNow.tv_sec % 60 ) * 1000000LL - sNow.tv_nsec / 1000, true );
}

void MainWindow::TimerTick( int nID )
{
	if( nID == TIME_TIMER )
		ShowTime();
	else
		Window::TimerTick( nID );
}

void MainWindow::Login()
{
	String zUser;
	String zPassword;
	Alert* pcAlert;

	if( !m_pcLoginView->GetUserNameAndPass( &zUser, &zPassword ) )
	{
		pcAlert = new Alert( MSG_ALERT_NOTSELECTED_TITLE, MSG_ALERT_NOTSELECTED_TEXT, Alert::ALERT_INFO, 0,
							MSG_ALERT_NOTSELECTED_OK.c_str(), NULL );
		pcAlert->Go( new Invoker() );
		return;
	}
	if( !CheckPassword( zUser, zPassword ) )
	{
		pcAlert = new Alert( MSG_ALERT_WRONGPASS_TITLE, MSG_ALERT_WRONGPASS_TEXT + "\n", Alert::ALERT_WARNING, 0,
							MSG_ALERT_WRONGPASS_OK.c_str(), NULL );
		pcAlert->Go( new Invoker( new Message( M_BAD_PASS ), this ) );
		return;
	}
	m_pcSettings->SetKeymapForUser( zUser, m_pcLoginView->GetKeymap() );
	m_pcSettings->SetActiveUser( zUser );
	m_pcSettings->Save();
	m_pcApp->Login( zUser );
}

void MainWindow::HandleMessage( Message* pcMessage )
{
	switch( pcMessage->GetCode() )
	{
		case M_LOGIN:
			Login();
			break;
		case M_SHUTDOWN:
		{
			ShutdownWindow* pcWindow = new ShutdownWindow();
			pcWindow->CenterInWindow( this );
			pcWindow->Show();
			pcWindow->MakeFocus();
			break;
		}
		case M_BAD_PASS:
			m_pcLoginView->ClearPassword();
			m_pcLoginView->FocusPassword();
			break;
		case M_SEL_CHANGED:
			m_pcLoginView->UserSelected();
			break;
		case M_USER_CHOSEN:
			m_pcLoginView->FocusPassword();
			break;
		case KeymapSelector::M_SELECT:
			m_pcApp->SetKeymap( m_pcLoginView->GetKeymap().c_str() );
			break;
		default:
			Window::HandleMessage( pcMessage );
	}
}
