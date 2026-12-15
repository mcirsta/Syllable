
/*
 *  aterm - x-term like terminal emulator for AtheOS
 *  Copyright (C) 1999  Kurt Skauen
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
 
#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

#include <gui/desktop.h>
#include <gui/guidefines.h>
#include <gui/image.h>
#include <gui/scrollbar.h>
#include <gui/window.h>
#include <util/application.h>
#include <util/message.h>
#include <util/messenger.h>
#include <util/resources.h>
#include <util/thread.h>

#include "pty.h"
#include "tview.h"
#include "messages.h"

using namespace os;

void SetDesktop( int nDesktop );

class MyWindow:public Window
{
      public:
	MyWindow( Rect cFrame, const char *pzName, const char *pzTitle, int nFlags, uint32_t nDesktopMask );

	bool OkToQuit();
	void HandleMessage( Message * pcMessage );

	void FrameMoved( const Point & cDelta );
};

class MyApp:public Application
{
      public:
	MyApp();
	 ~MyApp();
};

/**
 * Starts the shell and waits for its end, which closes the terminal. Both in
 * the same thread: the kernel gives a child only to the thread that made it.
 */
class Shell:public Thread
{
      public:
	Shell( char **apzArgv, const Messenger & cApp );

	int32_t Run();

      private:
	char **m_apzArgv;
	Messenger m_cApp;
};

TermSettings *g_pcSettings = NULL;
Window *g_pcWindow = NULL;
TermView *g_pcTermView = NULL;
ScrollBar *g_pcScrollBar = NULL;

Pty *g_pcPty = NULL;

int g_nShowHelp = 0;
int g_nShowVersion = 0;
int g_nDebugLevel = 0;
uint32_t g_nDesktop = os::Desktop::ACTIVE_DESKTOP;
bool g_bWindowBorder = true;
bool g_bFullScreen = false;


/**
 * Application constructor
 */
MyApp::MyApp():Application( "application/x-vnd.KHS-aterm" )
{
}

/**
 * The end of the terminal: the shell has ended, the window was closed or the
 * desktop ends.
 *
 * The thread that draws must be gone before the window is.
 */
MyApp::~MyApp()
{
	g_pcPty->Stop();
}


Shell::Shell( char **apzArgv, const Messenger & cApp ):Thread( "shell" ), m_cApp( cApp )
{
	m_apzArgv = apzArgv;
}

int32_t Shell::Run()
{
	pid_t hProcess = g_pcPty->StartShell( m_apzArgv );

	if( hProcess < 0 )
	{
		fprintf( stderr, "aterm: fork: %s\n", strerror( errno ) );
	}
	else
	{
		while( waitpid( hProcess, NULL, 0 ) < 0 && errno == EINTR )
			;
	}
	m_cApp.SendMessage( M_QUIT );
	return ( 0 );
}


/**
 * Terminal window constructor
 */
MyWindow::MyWindow( Rect cFrame, const char *pzName, const char *pzTitle, int nFlags, uint32_t nDesktopMask ):Window( cFrame, pzName, pzTitle, nFlags, nDesktopMask )
{
	/* Set Dock icon */
	os::BitmapImage *pcImage = new os::BitmapImage();
	os::Resources cRes( os::this_image() );
	pcImage->Load( cRes.GetResourceStream( "icon48x48.png" ) );
	SetIcon(pcImage->LockBitmap());
	delete(pcImage);
}

/**
 * Generic message handler
 *
 * Receives SCROLL messages and calls TermView::ScrollBack().
 */
void MyWindow::HandleMessage( Message * pcMsg )
{
	switch ( pcMsg->GetCode() )
	{
	case M_SCROLL:
		g_pcTermView->ScrollBack( g_pcScrollBar->GetValue().AsInt32() );
		break;

	default:
		Window::HandleMessage( pcMsg );
	}
}

/**
 * Generic window closing handler
 *
 * The window goes with the application.
 */
bool MyWindow::OkToQuit()
{
	Application::GetInstance()->PostMessage( M_QUIT );
	return( false );
}


/**
 * Generic window movement handler
 *
 * When terminal window is moved, changes are immediatly reflected to the settings structure.
 */
void MyWindow::FrameMoved( const Point & cDelta )
{
	g_pcSettings->SetPosition( IPoint( GetFrame().LeftTop(  ) ) );
}


/**
 * Opens a new terminal window
 *
 * This method heavily relies on global variables...
 */
void OpenWindow()
{
	Desktop cDesktop( g_nDesktop );
	IRect cWinRect = IRect( 0, 0, cDesktop.GetResolution().x + 200, cDesktop.GetResolution(  ).y + 200 );

	if( !g_bFullScreen )
	{
		/* Get window position from settings */
		cWinRect.left = g_pcSettings->GetPosition().x;
		cWinRect.top = g_pcSettings->GetPosition().y;
		cWinRect.right = cWinRect.left + 200;	/* temporary size */
		cWinRect.bottom = cWinRect.top + 200;
	}
	/* Instanciate window */
	g_pcWindow = new MyWindow( cWinRect, "_sterm_", "Syllable Terminal", g_bWindowBorder ? 0 : WND_NO_CLOSE_BUT | WND_NO_ZOOM_BUT | WND_NO_DEPTH_BUT | WND_NO_TITLE | WND_NO_BORDER, (g_nDesktop == os::Desktop::ACTIVE_DESKTOP ? CURRENT_DESKTOP : 1 << g_nDesktop) );

	Rect cTermFrame = g_pcWindow->GetBounds();
	Rect cScrollBarFrame = cTermFrame;

	/* Instanciate ScrollBar */
	g_pcScrollBar = new ScrollBar( cScrollBarFrame, "TermScroll", new Message( M_SCROLL ), 0, 24, VERTICAL, CF_FOLLOW_TOP | CF_FOLLOW_BOTTOM | CF_FOLLOW_RIGHT );

	cScrollBarFrame.left = cScrollBarFrame.right - g_pcScrollBar->GetPreferredSize( false ).x;
	g_pcScrollBar->SetFrame( cScrollBarFrame );

	cTermFrame.right = cScrollBarFrame.left - 1;

	/* Instanciate TermView */
	g_pcTermView = new TermView( cTermFrame, g_pcSettings, "TermView", CF_FOLLOW_ALL, WID_WILL_DRAW );

	/* Add childs to the window */
	g_pcWindow->AddChild( g_pcTermView );
	g_pcWindow->AddChild( g_pcScrollBar );
	g_pcWindow->SetDefaultWheelView( g_pcScrollBar );

	/* Compute window size and position from settings */
	IPoint cGlypSize( g_pcTermView->GetGlyphSize() );

	cWinRect.right = cWinRect.left + ( int )( cGlypSize.x * g_pcSettings->GetSize().x + cScrollBarFrame.Width(  ) );
	cWinRect.bottom = cWinRect.top + ( int )( cGlypSize.y * g_pcSettings->GetSize().y );

	if( g_bFullScreen )
	{
		Desktop cDesktop;

		g_pcWindow->SetFrame( Rect( 0, 0, cDesktop.GetResolution().x, cDesktop.GetResolution(  ).y ) );
	}

	else
		g_pcWindow->SetFrame( cWinRect, true );

	//Declare resize alignment 
	if( !g_bFullScreen )
	{
		g_pcWindow->SetAlignment( cGlypSize, IPoint( int ( cScrollBarFrame.Width() ) % int ( cGlypSize.x ), 0 ) );

		if( g_pcWindow->GetFrame().right >= Desktop(  ).GetResolution(  ).x )
		{
			g_pcWindow->MoveTo( Desktop().GetResolution(  ).x / 2 - g_pcWindow->GetFrame(  ).Width(  ) * 0.5f, g_pcWindow->GetFrame(  ).top );
		}

		if( g_pcWindow->GetFrame().bottom >= Desktop(  ).GetResolution(  ).y )
		{
			g_pcWindow->MoveTo( g_pcWindow->GetFrame().left, Desktop(  ).GetResolution(  ).y / 2 - g_pcWindow->GetFrame(  ).Height(  ) * 0.5f );
		}
		g_pcWindow->MakeFocus( true );
	}

	else
	{
		g_pcWindow->MoveTo( 0, 0 );
	}
	g_pcWindow->Show();
}

static struct option const long_opts[] = {
	{"debug", required_argument, NULL, 'd'},
	{"frame", required_argument, NULL, 'f'},
	{"fullscreen", no_argument, NULL, 'F'},
	{"ibeam_halo", no_argument, NULL, 'i'},
	{"noborder", no_argument, NULL, 'b'},
	{"help", no_argument, &g_nShowHelp, 'h'},
	{"version", no_argument, &g_nShowVersion, 'v'},
	{"screen", required_argument, NULL, 's'},
	{NULL, 0, NULL, 0}
};

/**
 * Display usual usage recommandations
 *
 */
static void usage( const char *pzName, bool bFull )
{
	printf( "Usage: %s [-bdfhisv] [command [args]]\n", pzName );
	if( bFull )
	{
		printf( "  -b --noborder       Hide the window border\n" );
		printf( "  -d --debug=level    Set amount of debug output to send to parent terminal\n" );
		printf( "  -f --frame=x,y,c,l  Set window position/size (left,top,cols,lines)\n" );
		printf( "  -F --fullscreen     Fullscreen the terminal\n" );
		printf( "  -h --help           Display this help and exit\n" );
		printf( "  -i --ibeam_halo     Put an white halo around the i-beam cursor\n" );
		printf( "  -s --screen=n       Open the terminal window on desktop n (between 1 and 32)\n" );
		printf( "  -v --version        Display version information and exit\n" );
	}
}


int main( int argc, char **argv )
{
	char zShellPath[PATH_MAX] = "/bin/bash";
	char zLogin[] = "--login";
	char *apzDefaultShellArgv[3] = { zShellPath, zLogin, NULL };
	char **apzShellArgv = apzDefaultShellArgv;
	int c;

	/* Instanciate Application */
	MyApp *pcMyApp;

	pcMyApp = new MyApp();

	/* load user's settings */
	g_pcSettings = new TermSettings();

	struct passwd *psPW = getpwuid( getuid() );

	if( psPW != NULL && psPW->pw_shell[0] != '\0' )
	{
		snprintf( zShellPath, sizeof( zShellPath ), "%s", psPW->pw_shell );
	}

	/* What follows the command belongs to it */
	while( ( c = getopt_long( argc, argv, "+hvFid:f:bs:", long_opts, ( int * )0 ) ) != EOF )
	{
		switch ( c )
		{
		case 0:
			break;
		case 'h':
			g_nShowHelp = true;
			break;
		case 'v':
			g_nShowVersion = true;
			break;
		case 'i':
			g_pcSettings->SetIBeam( true );
			break;
		case 'd':
			printf( "Debug level = %s\n", optarg );
			g_nDebugLevel = atol( optarg );
			break;
		case 'f':
			{
				int x, y, c, l;

				if( sscanf( optarg, "%d,%d,%d,%d", &x, &y, &c, &l ) != 4 )
				{
					usage( argv[0], false );
					exit( 1 );
				}
				g_pcSettings->SetPosition( IPoint( x, y ) );
				g_pcSettings->SetSize( IPoint( c, l ) );
			}
			break;

		case 'F':
			{
				g_bFullScreen = true;
			}
			break;
		case 'b':
			g_bWindowBorder = false;
			break;

		case 's':
			SetDesktop( atoi( optarg ) );
			break;

		default:
			usage( argv[0], false );
			exit( 1 );
			break;
		}
	}
	if( g_nShowVersion )
	{
		printf( "Syllable virtual terminal " VERSION "\n" );
		exit( 0 );
	}
	if( g_nShowHelp )
	{
		usage( argv[0], true );
		exit( 0 );
	}

	if( optind < argc )
	{
		apzShellArgv = argv + optind;
	}

	g_pcPty = new Pty();
	if( !g_pcPty->Open() )
	{
		fprintf( stderr, "aterm: no pseudo terminal: %s\n", strerror( errno ) );
		exit( 1 );
	}

	/* The shell starts with the size that the window got */
	OpenWindow();
	Shell *pcShell = new Shell( apzShellArgv, Messenger( pcMyApp ) );
	pcShell->Start();
	g_pcPty->Start();

	pcMyApp->Run();
	return ( 0 );
}

void SetDesktop( int nDesktop )
{
	if( nDesktop > 0 && nDesktop <= 32 ) /* Passed a specific desktop number */
	{
		g_nDesktop = nDesktop - 1;  /* system counts from 0, user counts from 1 */
	}
	else printf( "aterm: invalid parameter '%i' for -s option; defaulting to current desktop.\n", nDesktop );
}



