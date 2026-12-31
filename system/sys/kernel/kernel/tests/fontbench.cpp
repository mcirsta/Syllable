/* Manual only. Fork before starting the toolkit. Each client owns both
 * destinations and issues exactly the same drawing commands. */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include <gui/bitmap.h>
#include <gui/font.h>
#include <gui/view.h>
#include <gui/window.h>
#include <util/application.h>
#include <syllable/sysinfo.h>

using namespace os;

static double now()
{
	timespec t;
	clock_gettime( CLOCK_MONOTONIC, &t );
	return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
}

static void sendByte( int fd )
{
	if( write( fd, ".", 1 ) != 1 )
		_exit( 1 );
}

static void receiveByte( int fd )
{
	char c;
	if( read( fd, &c, 1 ) != 1 )
		_exit( 1 );
}

static void memory( const char *phase )
{
	system_info info;
	if( get_system_info( &info ) < 0 )
		_exit( 1 );
	printf( "fontmem %s %d\n", phase, int( info.nMaxPages - info.nFreePages ) * 4 );
}

int main( int argc, char **argv )
{
	setvbuf( stdout, NULL, _IOLBF, 0 );
	bool trace = argc == 2 && !strcmp( argv[1], "trace" );
	bool labels = argc == 2 && !strcmp( argv[1], "labels" );
	int scale = argc == 2 && !strcmp( argv[1], "long" ) ? 6 : 1;
	int start[4][2], done[4][2], id = 0;
	pid_t child[4];
	for( int i = 1; i < 4; ++i )
	{
		if( pipe( start[i] ) || pipe( done[i] ) || ( child[i] = fork() ) < 0 )
			return 1;
		if( child[i] == 0 )
		{
			id = i;
			close( start[i][1] );
			close( done[i][0] );
			break;
		}
		close( start[i][0] );
		close( done[i][1] );
	}
	char name[64];
	snprintf( name, sizeof( name ), "application/x-vnd.syllable-fontbench%d", id );
	new Application( name );
	Rect frame( 0, 0, 499, 89 );
	Bitmap target( 500, 90, CS_RGB32, Bitmap::ACCEPT_VIEWS | Bitmap::SHARE_FRAMEBUFFER );
	View *off = new View( frame, "bitmap" );
	target.AddChild( off );
	Window *win = new Window( frame + Point( 8, 8 + id * 96 ), "window", name, WND_NO_BORDER );
	View *on = new View( frame, "screen" );
	win->AddChild( on );
	win->Show();
	usleep( 300000 );
	win->Lock();
	win->Sync();
	target.Sync();
	const char *faces[] = { DEFAULT_FONT_REGULAR, DEFAULT_FONT_FIXED, DEFAULT_FONT_BOLD, DEFAULT_FONT_WINDOW };
	Font *regular = new Font( DEFAULT_FONT_REGULAR );
	Font *other = new Font( faces[id] );
	other->SetSize( 8.5f );
	const char *line = "marius@syllable ~/build $ cmake --build . -j4  100% done";
	auto barrier = [&]() {
		if( id )
		{
			sendByte( done[id][1] );
			receiveByte( start[id][0] );
		}
		else
			for( int i = 1; i < 4; ++i )
				receiveByte( done[i][0] );
	};
	const char *cases[] = { "line", "label", "mixed", "screen", "cold" };
	for( int test = labels ? 1 : 0; test < ( trace ? 1 : labels ? 2 : 5 ); ++test )
	{
		View *v = test == 3 ? on : off;
		Font *font = test == 2 ? other : regular;
		v->SetFont( font );
		v->SetDrawingMode( DM_COPY );
		auto sync = [&]() { if( v == on ) win->Sync(); else target.Sync(); };
		sync();
		for( int clients = 1; clients <= ( labels ? 1 : 4 ); clients *= 2 )
		{
			for( int round = 0; round < ( trace ? 2 : 6 ); ++round )
			{
				barrier();
				if( !id && !test && clients == 1 && !round )
					memory( "ready" );
				double begin = now();
				if( !id )
					for( int i = 1; i < 4; ++i )
						sendByte( start[i][1] );
				if( id < clients )
				{
					if( test == 4 )
					{
						/* Change size and synchronize each line to force fresh glyphs. */
						for( int j = 0; j < 8 * scale; ++j )
						{
							font->SetSize( 13 + j % 8 );
							v->DrawString( Point( 4, 36 ), line );
							sync();
						}
					}
					else
					{
						int count = labels ? 108000 : trace ? 1024 : ( test == 1 ? 1800 : 600 ) * scale;
						for( int j = 0; j < count; ++j )
							v->DrawString( Point( 4, 18 + j % 4 * 20 ), test == 1 ? "Save as..." : line );
						sync();
					}
					if( id )
						sendByte( done[id][1] );
				}
				if( !id )
				{
					for( int i = 1; i < clients; ++i )
						receiveByte( done[i][0] );
					printf( "fonts %s %d %d %.3f\n", cases[test], clients, round, now() - begin );
				}
			}
		}
	}
	barrier();
	if( id )
		_exit( 0 );
	memory( "end" );
	for( int i = 1; i < 4; ++i )
	{
		sendByte( start[i][1] );
		int status;
		if( waitpid( child[i], &status, 0 ) != child[i] || !WIFEXITED( status ) || WEXITSTATUS( status ) )
			return 1;
	}
	puts( "fontbench passed" );
	_exit( 0 );
}
