/* For window_test: a program with a window, on the application server that
 * the shell of the test started. The window has a line of text, a text field
 * and a button. It prints where they are on the screen, then what reaches
 * it: the content of the field each time the button is pressed, the window's
 * new place when it is moved, and the end when it is closed.
 */
#include <errno.h>
#include <stdio.h>

#include <appserver/protocol.h>
#include <util/messenger.h>
#include <gui/bitmap.h>
#include <gui/desktop.h>
#include <gui/exceptions.h>
#include <gui/button.h>
#include <gui/stringview.h>
#include <gui/textview.h>
#include <gui/window.h>
#include <util/application.h>
#include <util/message.h>

using namespace os;

enum { ID_PRESSED = 1 };

/* prints where something is, in pixels of the screen */
static void print_place( const char *pzName, Point cPos )
{
	printf( "%s at %d %d\n", pzName, ( int )cPos.x, ( int )cPos.y );
}

static Point middle( View *pcView )
{
	Rect cBounds = pcView->GetBounds();

	return ( pcView->ConvertToScreen( Point( cBounds.Width() / 2, cBounds.Height() / 2 ) ) );
}

class TestWindow : public Window
{
public:
	TestWindow() : Window( Rect( 200, 150, 519, 289 ), "test_window", "A window" )
	{
		m_pcText = new StringView( Rect( 10, 10, 309, 29 ), "text", "Syllable draws this line" );
		m_pcField = new TextView( Rect( 10, 40, 309, 64 ), "field", "" );
		m_pcButton = new Button( Rect( 110, 90, 209, 119 ), "button", "Press me", new Message( ID_PRESSED ) );
		AddChild( m_pcText );
		AddChild( m_pcField );
		AddChild( m_pcButton );
	}

	void PrintPlaces()
	{
		print_place( "corner", GetFrame().LeftTop() );
		print_place( "text", middle( m_pcText ) );
		print_place( "field", middle( m_pcField ) );
		print_place( "button", middle( m_pcButton ) );
	}

	virtual void HandleMessage( Message *pcMessage )
	{
		switch ( pcMessage->GetCode() )
		{
		case ID_PRESSED:
			printf( "pressed: %s\n", m_pcField->GetValue().AsString().c_str() );
			break;
		default:
			Window::HandleMessage( pcMessage );
			break;
		}
	}

	virtual void FrameMoved( const Point &cDelta )
	{
		Rect cFrame = GetFrame();

		printf( "moved to %d %d\n", ( int )cFrame.left, ( int )cFrame.top );
		Window::FrameMoved( cDelta );
	}

	virtual bool OkToQuit()
	{
		printf( "closed\n" );
		Application::GetInstance()->PostMessage( M_QUIT );
		return ( true );
	}

private:
	StringView *m_pcText;
	TextView *m_pcField;
	Button *m_pcButton;
};

int main()
{
	setvbuf( stdout, NULL, _IOLBF, 0 );

	Application *pcApp = new Application( "application/x-vnd.syllable-window_test" );
	{
		Desktop cDesktop;
		Bitmap cBitmap( 8, 8, CS_RGB32 );
		Bitmap cClone( cBitmap.GetHandle() );

		Message cRequest( AR_GET_DESKTOP_INFO ), cReply;
		int32_t hArea;
		IPoint cSize;
		cRequest.AddInt32( "desktop", Desktop::ACTIVE_DESKTOP );
		if ( Messenger( pcApp->GetAppPort() ).SendMessage( &cRequest, &cReply ) < 0 ||
			cReply.FindIPoint( "resolution", &cSize ) < 0 || cSize != cDesktop.GetResolution() ||
			cSize.x <= 0 || cSize.y <= 0 || cReply.FindInt32( "screen_area", &hArea ) == 0 ||
			cClone.LockRaster() == NULL )
			return 1;
		cBitmap.LockRaster()[0] = 42;
		if ( cClone.LockRaster()[0] != 42 )
			return 1;
		cBitmap.UnlockRaster();
		cClone.UnlockRaster();

		Bitmap cPrivate( 8, 8, CS_RGB32, 0 );
		try
		{
			Bitmap cInvalid( cPrivate.GetHandle() );
			return 1;
		}
		catch ( const GeneralFailure &cError )
		{
			if ( cError.code() != EINVAL )
				return 1;
		}
	}
	TestWindow *pcWindow = new TestWindow();

	pcWindow->Show();
	pcWindow->MakeFocus();
	pcWindow->Lock();
	pcWindow->PrintPlaces();
	pcWindow->Unlock();
	printf( "shown\n" );
	pcApp->Run();	/* this thread is the application's, until it quits */
	printf( "end\n" );
	return ( 0 );
}
