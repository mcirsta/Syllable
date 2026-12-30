/* Manual timings of scaled DrawBitmap calls through the appserver.
 * Two independent clients synchronize over pipes for the last workload. */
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
	int scale = argc == 2 && !strcmp( argv[1], "long" ) ? 16 : 1;
	int start[2], done[2];
	if( pipe( start ) || pipe( done ) )
		return 1;
	pid_t child = fork();
	if( child < 0 )
		return 1;
	close( start[child ? 0 : 1] );
	close( done[child ? 1 : 0] );
	setvbuf( stdout, NULL, _IOLBF, 0 );
	new Application( child ? "application/x-vnd.syllable-scaling" : "application/x-vnd.syllable-scaling-peer" );
	const int flags = Bitmap::ACCEPT_VIEWS | Bitmap::SHARE_FRAMEBUFFER;
	Bitmap src( 1280, 720, CS_RGBA32 ), dst( 1920, 1080, CS_RGB32, flags );
	View *view = new View( dst.GetBounds(), "full" );
	dst.AddChild( view );
	dst.Sync();
	uint8_t *pixels = src.LockRaster();
	for( int y = 0; y < 720; ++y )
		for( int x = 0; x < 1280; ++x )
			( (uint32_t *)( pixels + y * src.GetBytesPerRow() ) )[x] = (uint32_t)( x + y * 1280 ) * 2654435761u;
	src.UnlockRaster();
	auto run = [&]( Bitmap &out, View *v, Bitmap &in, int w, int h, int width, int height, int n ) {
		double begin = now();
		for( int i = 0; i < n * scale; ++i )
			v->DrawBitmap( &in, Rect( 0, 0, w - 1, h - 1 ), Rect( 0, 0, width - 1, height - 1 ) );
		out.Sync();
		return now() - begin;
	};
	auto pair = [&]() { run( dst, view, src, 640, 360, 960, 540, 4 ); };
	if( !child )
	{
		signalPeer( done[1] );
		for( int i = 0; i < 8; ++i )
		{
			waitPeer( start[0] );
			pair();
			signalPeer( done[1] );
		}
		_exit( 0 );
	}
	waitPeer( done[0] );
	Bitmap low( 960, 540, CS_RGB16, flags ), packed( 640, 360, CS_RGB16 );
	View *small = new View( low.GetBounds(), "low" );
	low.AddChild( small );
	low.Sync();
	memset( packed.LockRaster(), 0x96, packed.GetBytesPerRow() * 360 );
	packed.UnlockRaster();
	Region strips;
	for( int x = 0; x < 960; x += 60 )
		strips.Include( IRect( x, 0, x + 47, 539 ) );
	for( int i = 0; i < 8; ++i )
	{
		double twice = run( dst, view, src, 640, 360, 1280, 720, 2 );
		double four = run( dst, view, src, 320, 180, 1280, 720, 2 );
		double half = run( dst, view, src, 1280, 720, 640, 360, 8 );
		double full = run( dst, view, src, 1280, 720, 1920, 1080, 1 );
		double down = run( dst, view, src, 1280, 720, 853, 479, 4 );
		double vertical = run( dst, view, src, 1280, 360, 1280, 720, 2 );
		view->SetDrawingRegion( strips );
		dst.Sync();
		double clipped = run( dst, view, src, 640, 360, 960, 540, 4 );
		view->ClearDrawingRegion();
		dst.Sync();
		printf( "zoom %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n", i, twice, four, half, full, down, vertical, clipped );
		double rgb = run( low, small, packed, 640, 360, 960, 540, 4 );
		double expand = run( dst, view, packed, 640, 360, 960, 540, 4 );
		double reduce = run( low, small, src, 1280, 720, 960, 540, 4 );
		view->SetDrawingMode( DM_BLEND );
		dst.Sync();
		double blend = run( dst, view, src, 640, 360, 960, 540, 4 );
		view->SetDrawingMode( DM_COPY );
		dst.Sync();
		printf( "convert %d %.3f %.3f %.3f %.3f\n", i, rgb, expand, reduce, blend );
		double begin = now();
		signalPeer( start[1] );
		pair();
		waitPeer( done[0] );
		printf( "pair %d %.3f\n", i, now() - begin );
	}
	int status;
	_exit( waitpid( child, &status, 0 ) == child && WIFEXITED( status ) && !WEXITSTATUS( status ) ? 0 : 1 );
}
