/* Manual benchmark. Present each change separately through Window::Sync(). */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <gui/bitmap.h>
#include <gui/window.h>
#include <gui/view.h>
#include <util/application.h>

using namespace os;

static double now()
{
	timespec t;
	clock_gettime( CLOCK_MONOTONIC, &t );
	return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
}

int main( int argc, char **argv )
{
	setvbuf( stdout, NULL, _IOLBF, 0 );
	bool trace = argc == 2 && !strcmp( argv[1], "trace" );
	int count = trace ? 1 : argc == 2 && !strcmp( argv[1], "long" ) ? 512 : 64;
	new Application( "application/x-vnd.syllable-damagebench" );
	Window *window = new Window( Rect( 20, 30, 659, 449 ), "bench", "Presentation", WND_NO_BORDER );
	View *v = new View( Rect( 0, 0, 639, 419 ), "surface" );
	window->AddChild( v );
	Bitmap image( 640, 420, CS_RGB32 );
	memset( image.LockRaster(), 0x91, image.GetBytesPerRow() * 420 );
	image.UnlockRaster();
	window->Show();
	usleep( 300000 );
	window->Lock();
	window->Sync();
	auto batch = [&]( auto draw ) {
		double start = now();
		for( int i = 0; i < count; ++i )
		{
			draw( i );
			window->Sync();
		}
		return now() - start;
	};
	auto cursor = [&]( int i ) {
		v->SetFgColor( Color32_s( i & 1 ? 0 : 255, 0, 0 ) );
		v->DrawLine( Point( 42, 40 ), Point( 42, 55 ) );
	};
	for( int round = 0; round < ( trace ? 1 : 8 ); ++round )
	{
		printf( "damage %d", round );
		printf( " %.3f", batch( [&]( int i ) { v->SetFgColor( Color32_s( i & 1, 0, 0 ) ); } ) );
		printf( " %.3f", batch( cursor ) );
		printf( " %.3f", batch( [&]( int i ) {
			int x = 20 + i % 60 * 9;
			v->FillRect( Rect( x, 60, x + 17, 79 ), Color32_s( 0, 0, 0 ) );
			v->SetFgColor( Color32_s( 255, 255, 255 ) );
			v->DrawString( Point( x, 74 ), "M" );
			v->DrawLine( Point( x + 9, 60 ), Point( x + 9, 77 ) );
		} ) );
		printf( " %.3f", batch( [&]( int i ) {
			v->DrawSelectedText( Rect( 8, 80, 600, 99 ), "Select some text in an editor",
			                     IPoint( 10, 87 ), IPoint( 40 + i % 80, 87 ) );
		} ) );
		printf( " %.3f", batch( [&]( int i ) {
			int x = 10 + i % 100;
			v->FillRect( Rect( x, 120, x + 39, 135 ), Color32_s( i & 255, 40, 100 ) );
			v->DrawBitmap( &image, Rect( 0, 0, 15, 15 ), Rect( x + 40, 120, x + 55, 135 ) );
		} ) );
		printf( " %.3f", batch( [&]( int ) {
			v->ScrollRect( Rect( 0, 16, 639, 419 ), Rect( 0, 0, 639, 403 ) );
			v->FillRect( Rect( 0, 404, 639, 419 ), Color32_s( 0, 0, 0 ) );
			v->DrawString( Point( 2, 416 ), "one more line" );
		} ) );
		printf( " %.3f\n", batch( [&]( int ) {
			v->DrawBitmap( &image, image.GetBounds(), image.GetBounds() );
		} ) );
	}
	window->Unlock();
	Window *cover = new Window( Rect( 340, 30, 659, 449 ), "cover", "Cover", WND_NO_BORDER );
	cover->Show();
	usleep( 300000 );
	window->Lock();
	window->Sync();
	for( int round = 0; round < ( trace ? 1 : 8 ); ++round )
		printf( "overlap %d %.3f\n", round, batch( cursor ) );
	window->Unlock();

	/* Unrelated controls in another window must not need a paint walk
	 * just because this window moved its caret. */
	cover->Lock();
	for( int i = 0; i < 120; ++i )
	{
		int x = i % 10 * 30, y = i / 10 * 30;
		cover->AddChild( new View( Rect( x, y, x + 23, y + 23 ), "cell" ) );
	}
	cover->Unlock();
	usleep( 300000 );
	window->Lock();
	window->Sync();
	for( int round = 0; round < ( trace ? 1 : 8 ); ++round )
	{
		double caret = batch( cursor );
		double state = batch( [&]( int i ) { v->SetFgColor( Color32_s( i & 1, 0, 0 ) ); } );
		printf( "busy %d %.3f %.3f\n", round, caret, state );
	}
	_exit( 0 );
}
