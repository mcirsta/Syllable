/* Manual reference: convert the whole source into one shared bitmap,
 * scale in the server and wait before reusing it. Works with Stage 3B.1. */
#include <media/playback.h>
#include <gui/bitmap.h>
#include <gui/desktop.h>
#include <gui/window.h>
#include <util/application.h>
#include <syllable/sysinfo.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <unistd.h>
using namespace os;

static int64_t now()
{
	timespec t;
	clock_gettime( CLOCK_MONOTONIC, &t );
	return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static uint32_t clip( int x ) { return std::clamp( ( x + 128 ) >> 8, 0, 255 ); }

// Limited range BT.601 for SD and BT.709 for HD. Test patterns only.
static void convert( const PlaybackFrame &f, Bitmap &image )
{
	bool hd = f.Height() >= 720;
	auto dst = image.LockRaster();
	for( int y = 0; y < f.Height(); ++y )
	{
		auto row = reinterpret_cast<uint32_t *>( dst + image.GetBytesPerRow() * y );
		auto luma = f.Plane( 0 ) + y * f.Stride( 0 );
		auto u = f.Plane( 1 ) + ( y / 2 ) * f.Stride( 1 );
		auto v = f.Plane( 2 ) + ( y / 2 ) * f.Stride( 2 );
		for( int x = 0; x < f.Width(); ++x )
		{
			int c = 298 * ( luma[x] - 16 ), d = u[x/2] - 128, e = v[x/2] - 128;
			row[x] = 0xff000000u | clip( c + ( hd ? 459 : 409 ) * e ) << 16 |
				clip( c - ( hd ? 55 : 100 ) * d - ( hd ? 136 : 208 ) * e ) << 8 |
				clip( c + ( hd ? 541 : 516 ) * d );
		}
	}
	image.UnlockRaster();
}

static void run( Window *win, View *view, const char *path, int limit )
{
	Playback decoder;
	PlaybackFrame frame;
	Bitmap *bitmap = nullptr;
	system_info before, after;
	get_system_info( &before );
	int64_t start = now(), rgb = 0, draw = 0, first = 0;
	if( decoder.Open( path ) < 0 )
		_exit( 2 );
	int count = 0;
	while( count < limit )
	{
		if( decoder.Next( frame ) != 1 )
			_exit( 3 );
		if( frame.GetFormat() != PlaybackFrame::YUV420P )
			continue;
		if( !bitmap )
			bitmap = new Bitmap( frame.Width(), frame.Height(), CS_RGB32 );
		auto t = now();
		convert( frame, *bitmap );
		auto ready = now();
		win->Lock();
		view->DrawBitmap( bitmap, bitmap->GetBounds(), view->GetBounds() );
		win->Sync();
		win->Unlock();
		auto end = now();
		if( !count++ )
			first = end - start;
		rgb += ready - t;
		draw += end - ready;
	}
	int64_t elapsed = now() - start, active = 0;
	get_system_info( &after );
	for( int i = 0; i < after.nCPUCount; ++i )
		active += after.asCPUInfo[i].nActiveTime - before.asCPUInfo[i].nActiveTime;
	printf( "video before %s frames=%d fps=%.2f first_ms=%.2f rgb_ms=%.3f draw_ms=%.3f cpu=%.1f delta_KiB=%d\n",
		path, count, count * 1e6 / elapsed, first / 1e3, rgb / ( count * 1e3 ), draw / ( count * 1e3 ),
		100.0 * active / ( elapsed * after.nCPUCount ), ( before.nFreePages - after.nFreePages ) * 4 );
	delete bitmap;
}

int main( int argc, char **argv )
{
	setvbuf( stdout, nullptr, _IOLBF, 0 );
	bool quick = argc == 2 && !strcmp( argv[1], "quick" );
	new Application( "application/x-vnd.syllable-video-reference" );
	auto win = new Window( Rect( 20, 40, 659, 399 ), "test", "Video reference", WND_NO_BORDER );
	auto view = new View( win->GetBounds(), "picture" );
	win->AddChild( view );
	win->Show();
	usleep( 250000 );
	run( win, view, "/boot/sd.mp4", 48 );
	run( win, view, "/boot/hd.mp4", quick ? 18 : 120 );
	run( win, view, "/boot/fullhd.mp4", quick ? 12 : 60 );
	run( win, view, "/boot/uhd.mp4", quick ? 3 : 12 );
	win->Lock();
	IPoint size = Desktop().GetResolution();
	int scale = std::min( 80, std::min( size.x/16, size.y/9 ) );
	win->SetFrame( Rect( 0,0,16*scale-1,9*scale-1 ) );
	view->SetFrame( win->GetBounds() );
	win->Unlock();
	usleep( 100000 );
	printf( "reference %dx%d\n", 16*scale, 9*scale );
	run( win, view, "/boot/hd.mp4", quick ? 12 : 120 );
	run( win, view, "/boot/fullhd.mp4", quick ? 9 : 60 );
	puts( "reference passed" );
	_exit( 0 );
}
