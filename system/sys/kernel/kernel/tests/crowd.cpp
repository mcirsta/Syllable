/* For crowd_test: many programs that come and go at the same time, on the
 * application server that the shell of the test started. Its threads, one for
 * each program and each window, then use what they share all at once: the
 * focus, the fonts, the pictures and the events.
 *
 * crowd PROGRAMS SECONDS: PROGRAMS programs at a time. Each opens a few windows,
 * changes the fonts of their views, their titles, their icons and the focus,
 * hides and shows them, watches the windows of the others, and ends without a goodbye when each of
 * its windows has been drawn; then the next one takes its place. It ends badly
 * if a window is not drawn: it is not on the screen.
 */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <condition_variable>
#include <map>
#include <mutex>
#include <sys/wait.h>

#include <gui/bitmap.h>
#include <gui/font.h>
#include <gui/stringview.h>
#include <gui/window.h>
#include <util/application.h>
#include <util/event.h>
#include <util/message.h>

using namespace os;

enum { WINDOWS = 6, VIEWS = 2, FONTS = 8, ROUNDS = 6, ID_WINDOWS = 1 };

static double now()
{
	struct timespec sNow;

	clock_gettime( CLOCK_MONOTONIC, &sNow );
	return ( sNow.tv_sec + sNow.tv_nsec / 1e9 );
}

static std::mutex g_cLock;
static std::condition_variable g_cDrawn;

/* a text that knows whether it was asked to draw itself */
class CrowdView : public StringView
{
public:
	CrowdView( const Rect & cFrame ) : StringView( cFrame, "text", "One of many" ) { m_bDrawn = false; }

	virtual void Paint( const Rect & cUpdateRect )
	{
		StringView::Paint( cUpdateRect );
		std::lock_guard<std::mutex> cLock( g_cLock );
		m_bDrawn = true;
		g_cDrawn.notify_all();
	}

	bool m_bDrawn;
};

class CrowdWindow : public Window
{
public:
	CrowdWindow( const Rect & cFrame ) : Window( cFrame, "crowd", "Crowd" )
	{
		for( int i = 0; i < VIEWS; ++i )
		{
			m_apcViews[i] = new CrowdView( Rect( 5, 2 + i * 20, 109, 21 + i * 20 ) );
			AddChild( m_apcViews[i] );
		}
	}

	/* Each font goes as soon as the next one takes its place, while the
	 * server's thread for the window can still be giving it to the view. */
	void ChangeFonts( int nRound )
	{
		Font *apcFonts[FONTS];

		for( int i = 0; i < FONTS; ++i )
		{
			apcFonts[i] = new Font();
			apcFonts[i]->SetFamilyAndStyle( SYS_FONT_FAMILY, i & 1 ? SYS_FONT_BOLD : SYS_FONT_PLAIN );
			apcFonts[i]->SetProperties( 7.0f + ( nRound + i ) % 6 );
		}
		for( int i = 0; i < FONTS; ++i )
		{
			m_apcViews[i % VIEWS]->SetFont( apcFonts[i] );
			apcFonts[i]->Release();
			Flush();
		}
	}

	void ShowAgain()
	{
		{
			std::lock_guard<std::mutex> cLock( g_cLock );
			m_apcViews[0]->m_bDrawn = false;
		}
		Show( true );
		Flush();
	}

	/* the time is only a limit */
	bool WaitDrawn()
	{
		std::unique_lock<std::mutex> cLock( g_cLock );

		return ( g_cDrawn.wait_for( cLock, std::chrono::seconds( 120 ), [this]() { return ( m_apcViews[0]->m_bDrawn ); } ) );
	}

private:
	CrowdView *m_apcViews[VIEWS];
};

static void one_program( int nPlace )
{
	/* nobody asks for it by this name: there are several of them */
	new Application( "application/x-vnd.syllable-crowd" );
	CrowdWindow *apcWindows[WINDOWS];

	srand( getpid() );
	for( int i = 0; i < WINDOWS; ++i )
	{
		/* a place where nothing covers it */
		float vLeft = 10 + ( nPlace * WINDOWS + i ) % 8 * 126;
		float vTop = 40 + ( nPlace * WINDOWS + i ) / 8 * 80;

		apcWindows[i] = new CrowdWindow( Rect( vLeft, vTop, vLeft + 114, vTop + 44 ) );
		apcWindows[i]->Show();
	}
	for( int nRound = 0; nRound < ROUNDS; ++nRound )
	{
		CrowdWindow *pcWindow = apcWindows[nRound % WINDOWS];
		Bitmap *pcIcon = new Bitmap( 16, 16, CS_RGB32 );

		pcWindow->Lock();
		pcWindow->MakeFocus();
		pcWindow->ChangeFonts( nRound );
		pcWindow->SetTitle( nRound & 2 ? "Crowd" : "More of a crowd" );
		pcWindow->SetIcon( pcIcon );
		pcWindow->Unlock();
		delete pcIcon;

		/* each comes back in front of all others */
		for( int i = 0; i < WINDOWS; ++i )
		{
			apcWindows[i]->Lock();
			apcWindows[i]->Show( false );
			apcWindows[i]->Flush();
			apcWindows[i]->ShowAgain();
			apcWindows[i]->Unlock();
		}

		/* the server sends what it knows of all windows */
		Event cWindows;

		pcWindow->Lock();
		cWindows.SetToRemote( "os/Window/", -1 );
		cWindows.SetMonitorEnabled( true, pcWindow, ID_WINDOWS );
		cWindows.SetMonitorEnabled( false );
		pcWindow->Unlock();
	}
	for( int i = 0; i < WINDOWS; ++i )
	{
		if( !apcWindows[i]->WaitDrawn() )
		{
			printf( "crowd: window %d of the program at place %d is not drawn\n", i, nPlace );
			_exit( 1 );
		}
	}
	usleep( rand() % 20000 );
	_exit( 0 );
}

/* starts a program at a place of the screen, and gives its process */
static pid_t start( int nPlace )
{
	pid_t hProcess = fork();

	if( hProcess == 0 )
	{
		one_program( nPlace );
	}
	return ( hProcess );
}

int main( int argc, char **argv )
{
	int nPrograms = argc > 1 ? atoi( argv[1] ) : 6;
	double vEnd = now() + ( argc > 2 ? atoi( argv[2] ) : 10 );
	std::map<pid_t, int> cPlaces;
	int nStarted = 0;
	int nWrong = 0;
	int nStatus;
	pid_t hEnded;

	setvbuf( stdout, NULL, _IOLBF, 0 );
	for( ; nStarted < nPrograms; ++nStarted )
	{
		cPlaces[start( nStarted )] = nStarted;
	}
	while( ( hEnded = wait( &nStatus ) ) > 0 )
	{
		nWrong += nStatus != 0;
		if( nWrong == 0 && now() < vEnd )
		{
			cPlaces[start( cPlaces[hEnded] )] = cPlaces[hEnded];
			++nStarted;
		}
	}
	printf( "crowd: %d programs came and went, %d of them badly\n", nStarted, nWrong );
	return ( nWrong != 0 );
}
