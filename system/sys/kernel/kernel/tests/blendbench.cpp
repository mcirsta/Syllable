/* Manual benchmark. Fork before the toolkit starts either application. */
#include <syllable/sysinfo.h>
#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include <gui/bitmap.h>
#include <gui/region.h>
#include <gui/view.h>
#include <util/application.h>

using namespace os;

static double now()
{
	timespec s;
	clock_gettime( CLOCK_MONOTONIC, &s );
	return s.tv_sec * 1000.0 + s.tv_nsec / 1000000.0;
}

static void signalPeer( int fd )
{
	if( write( fd, ".", 1 ) != 1 )
		_exit( 1 );
}

static void waitPeer( int fd )
{
	char c;
	if( read( fd, &c, 1 ) != 1 )
		_exit( 1 );
}

int main( int argc, char **argv )
{
	int scale = argc == 2 && !strcmp( argv[1], "long" ) ? 12 : 1;
	int start[2], done[2];
	if( pipe( start ) || pipe( done ) )
		return 1;
	pid_t child = fork();
	if( child < 0 )
		return 1;
	close( start[child ? 0 : 1] );
	close( done[child ? 1 : 0] );
	setvbuf( stdout, NULL, _IOLBF, 0 );
	new Application( child ? "application/x-vnd.syllable-blending" : "application/x-vnd.syllable-blending-peer" );
	Bitmap target( 512, 256, CS_RGB32, Bitmap::ACCEPT_VIEWS | Bitmap::SHARE_FRAMEBUFFER );
	View *v = new View( target.GetBounds(), "text" );
	target.AddChild( v );
	target.Sync();
	const char *line = "marius@syllable ~/build $ cmake --build . -j4  100% done";
	auto terminal = [&]() {
		for( int i = 0; i < 300 * scale; ++i )
			v->DrawString( Point( 4, 18 + i % 12 * 20 ), line );
		target.Sync();
	};
	if( !child )
	{
		signalPeer( done[1] );
		for( int i = 0; i < 8; ++i )
		{
			waitPeer( start[0] );
			terminal();
			signalPeer( done[1] );
		}
		_exit( 0 );
	}
	waitPeer( done[0] );
	Bitmap image( 256, 192, CS_RGBA32 ), icon( 32, 32, CS_RGBA32 );
	auto pattern = []( Bitmap &bitmap, int type ) {
		auto p = (uint32_t *)bitmap.LockRaster();
		for( int y = 0; y <= bitmap.GetBounds().Height(); ++y )
			for( int x = 0; x <= bitmap.GetBounds().Width(); ++x )
			{
				uint32_t value = ( x + 257u * y ) * 2654435761u;
				int r = ( x - 16 ) * ( x - 16 ) + ( y - 16 ) * ( y - 16 );
				unsigned a = type == 0 ? value >> 24 : type == 1 ? ( ( x / 32 + y / 16 ) % 2 ) * 255 :
				             r > 210 ? 0 : r < 160 ? 255 : ( 210 - r ) * 5;
				p[y * bitmap.GetBytesPerRow() / 4 + x] = ( value & 0xffffff ) | ( a << 24 );
			}
		bitmap.UnlockRaster();
	};
	pattern( icon, 2 );
	Region strips;
	for( int i = 0; i < 512; i += 32 )
		strips.Include( IRect( i, 0, i + 25, 255 ) );
	const Rect rect( 0, 0, 255, 191 );
	auto timeBatch = [&]( auto work ) {
		target.Sync();
		double begin = now();
		work();
		target.Sync();
		return now() - begin;
	};
	for( int round = 0; round < 8; ++round )
	{
		v->SetDrawingMode( DM_BLEND );
		printf( "alpha %d", round );
		for( int a : { 0, 127, 255 } )
			printf( " %.3f", timeBatch( [&]() {
				for( int i = 0; i < 32 * scale; ++i )
					v->FillRect( rect, Color32_s( 80, 140, 180, a ) );
			} ) );
		for( int kind = 0; kind < 3; ++kind )
		{
			Bitmap &src = kind == 2 ? icon : image;
			if( kind != 2 )
				pattern( image, kind );
			printf( " %.3f", timeBatch( [&]() {
				for( int i = 0; i < ( kind == 2 ? 800 : 32 ) * scale; ++i )
					v->DrawBitmap( &src, src.GetBounds(), src.GetBounds() );
			} ) );
		}
		printf( " %.3f\n", timeBatch( [&]() {
			for( int i = 0; i < 1200 * scale; ++i )
				v->FillRect( Rect( 1, 1, 40, 16 ), Color32_s( 10, 52, 97, 160 ) );
		} ) );
		v->SetFgColor( Color32_s( 47, 105, 179, 193 ) );
		printf( "text %d", round );
		for( auto mode : { DM_COPY, DM_OVER, DM_BLEND } )
		{
			v->SetDrawingMode( mode );
			printf( " %.3f", timeBatch( terminal ) );
		}
		v->SetDrawingMode( DM_COPY );
		for( int kind = 0; kind < 3; ++kind )
			printf( " %.3f", timeBatch( [&]() {
				for( int i = 0; i < 700 * scale; ++i )
				{
					if( kind )
						v->SetFgColor( Color32_s( 47, 105, 179 + ( kind == 2 && i % 2 ), 193 ) );
					v->DrawString( Point( 5, 23 ), "Save as..." );
				}
			} ) );
		printf( " %.3f", timeBatch( [&]() {
			for( int i = 0; i < 400 * scale; ++i )
				v->DrawText( rect, "_Open file...    Ctrl+O", DTF_UNDERLINES | DTF_ALIGN_MIDDLE );
		} ) );
		v->SetDrawingRegion( strips );
		printf( " %.3f\n", timeBatch( terminal ) );
		v->ClearDrawingRegion();
		target.Sync();
		double startTime = now();
		signalPeer( start[1] );
		terminal();
		waitPeer( done[0] );
		printf( "duet %d %.3f\n", round, now() - startTime );
	}
	int status;
	if( waitpid( child, &status, 0 ) != child || !WIFEXITED( status ) || WEXITSTATUS( status ) )
		return 1;

	auto used = [&]() {
		target.Sync();
		system_info info;
		if( get_system_info( &info ) < 0 )
			_exit( 1 );
		return (int)( info.nMaxPages - info.nFreePages ) * 4;
	};
	usleep( 200000 );
	int base = used();
	View *cells[512];
	for( int y = 0; y < 16; ++y )
	{
		View *row = new View( Rect( 0, y * 16, 511, y * 16 + 15 ), "row" );
		for( int x = 0; x < 32; ++x )
		{
			View *cell = new View( Rect( x * 16, 0, x * 16 + 15, 15 ), "cell" );
			row->AddChild( cell );
			cells[y * 32 + x] = cell;
		}
		v->AddChild( row );
	}
	int empty = used();
	for( auto cell : cells )
		cell->DrawString( Point( 0, 12 ), "a" );
	printf( "ram 0 %d %d\n", empty - base, used() - base );
	_exit( 0 );
}
