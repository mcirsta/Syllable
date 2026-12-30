/* Manual benchmark of layout commands processed through Window::Sync().
 * Hold the window lock during each series to exclude asynchronous paints. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <gui/view.h>
#include <gui/window.h>
#include <util/application.h>

using namespace os;

static double now()
{
	timespec s;
	clock_gettime( CLOCK_MONOTONIC, &s );
	return s.tv_sec * 1000.0 + s.tv_nsec / 1000000.0;
}

int main( int argc, char **argv )
{
	int count = argc > 1 ? atoi( argv[1] ) : 0;
	if( count != 10 && count != 50 && count != 200 )
		return 1;
	int scale = argc > 2 && !strcmp( argv[2], "long" ) ? ( count == 200 ? 2 : 10 ) : 1;
	setvbuf( stdout, NULL, _IOLBF, 0 );
	new Application( "application/x-vnd.syllable-layoutbench" );
	Window *window = new Window( Rect( 30, 30, 549, 349 ), "layout", "Layout" );
	View *panel = new View( Rect( 0, 0, 509, 249 ), "panel", CF_FOLLOW_ALL );
	View *cells[200];
	for( int i = 0; i < count; ++i )
	{
		int x = i % 20 * 25, y = i / 20 * 24;
		cells[i] = new View( Rect( x, y, x + 19, y + 17 ), "cell", CF_FOLLOW_RIGHT );
		panel->AddChild( cells[i] );
	}
	window->AddChild( panel );
	View *group = NULL;
	if( count == 50 )
	{
		group = new View( Rect( 0, 255, 509, 309 ), "group" );
		for( int i = 0; i < 5; ++i )
		{
			View *row = new View( Rect( 0, i * 10, 479, i * 10 + 9 ), "row", CF_FOLLOW_ALL );
			for( int j = 0; j < 10; ++j )
				row->AddChild( new View( Rect( j * 45, 0, j * 45 + 39, 8 ), "item", CF_FOLLOW_RIGHT ) );
			group->AddChild( row );
		}
		window->AddChild( group );
	}
	window->Show();
	usleep( 300000 );
	window->Lock();
	window->Sync();
	for( int round = 0; round < 8; ++round )
	{
		double start = now();
		int repeats = count == 10 ? 20 : count == 50 ? 6 : 2;
		for( int j = 0; j < repeats * scale; ++j )
		{
			window->ResizeTo( 520 - ( j & 1 ), 319 );
			window->Sync();
		}
		printf( "resize%d %d %.3f\n", count, round, now() - start );
		if( count != 50 )
			continue;
		start = now();
		for( int j = 0; j < 8 * scale; ++j )
		{
			for( int i = 0; i < count; ++i )
				cells[i]->MoveBy( 0, j & 1 ? -1 : 1 );
			window->Sync();
		}
		double moved = now();
		for( int j = 0; j < 8 * scale; ++j )
		{
			group->ResizeTo( 510 - ( j & 1 ), 54 );
			window->Sync();
		}
		double nested = now();
		for( int j = 0; j < 16 * scale; ++j )
		{
			for( int i = 0; i < 100; ++i )
				cells[0]->Invalidate( Rect( i % 8, 0, i % 8 + 5, 6 ) );
			window->Sync();
		}
		double invalid = now();
		for( int j = 0; j < 8 * scale; ++j )
		{
			group->Show( j & 1 );
			window->Sync();
		}
		double shown = now();
		for( int j = 0; j < 8 * scale; ++j )
		{
			for( int i = 0; i < count; ++i )
			{
				cells[i]->MoveBy( 0, j & 1 ? -1 : 1 );
				if( i % 5 == 4 )
					cells[i]->FillRect( Rect( 1, 1, 5, 5 ) );
			}
			window->Sync();
		}
		printf( "layout %d %.3f %.3f %.3f %.3f %.3f\n", round, moved - start,
		        nested - moved, invalid - nested, shown - invalid, now() - shown );
	}
	window->Unlock();
	_exit( 0 );
}
