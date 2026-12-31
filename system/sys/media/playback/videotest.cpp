/* Off-image silent player and manual end-to-end checks. */
#include <media/videocontrols.h>
#include <media/playback.h>
#include <gui/desktop.h>
#include <gui/window.h>
#include <util/application.h>
#include <syllable/sysinfo.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <unistd.h>
using namespace os;

static const Rect home( 20,40,659,399 );

class Screen : public VideoControls
{
public:
	explicit Screen( const Rect &frame ) : VideoControls( frame ) {}
	std::string file;
	bool paused = false, full = false;
	Rect saved;
	bool animate = false, autoReveal = false;
	int step = 0;
	int actions = 0;
	int64_t target = -1;

	void PaintOverlay( const VideoOverlayFrame &frame ) override
	{
		if( autoReveal )
		{
			autoReveal = false;
			RevealControls();
		}
		if( animate )
		{
			// Sweep the same transition repeatedly, independent of host
			// speed. Ten pictures in each direction at a nominal 60 Hz.
			float reveal = 1.f - std::abs( ( step++ % 20 ) - 10 ) / 10.f;
			DrawControls( frame, reveal );
		}
		else
			VideoControls::PaintOverlay( frame );
	}

	void ControlInvoked( Action action, int64_t us ) override
	{
		++actions;
		if( action == Fullscreen )
		{
			auto win = GetWindow();
			if( !full )
				saved = win->GetFrame();
			full = !full;
			IPoint size = Desktop().GetResolution();
			win->SetFlags( full ? WND_NO_BORDER : 0 );
			win->SetFrame( full ? Rect( 0,0,size.x-1,size.y-1 ) : saved );
			puts( full ? "player fullscreen" : "player window" );
			return;
		}
		if( Stats().finished )
		{
			paused = false;
			GetWindow()->SetTitle( "Silent video    |    Space pause    R restart    F fullscreen    Q quit" );
			if( Open( file.c_str() ) < 0 || action == PlayPause )
				return;
		}
		if( action == PlayPause )
		{
			Pause( paused = !paused );
			puts( paused ? "player paused" : "player resumed" );
		}
		else if( Seek( us ) )
		{
			target = us;
			printf( "player seek %lld\n", (long long)us );
		}
	}

	void PlaybackEnded( int error ) override
	{
		if( !file.empty() )
		{
			Invalidate();
			Flush();
			if( error )
				printf( "playback failed %d\n", error );
			GetWindow()->SetTitle( error ? "Cannot play video    |    Q quit" : "Video ended    |    R restart    Q quit" );
		}
	}

	void KeyDown( const char *key, const char *, uint32_t ) override
	{
		switch( *key )
		{
			case ' ': ControlInvoked( PlayPause, 0 ); break;
			case 'r': ControlInvoked( SeekTo, 0 ); break;
			case 'f': ControlInvoked( Fullscreen, 0 ); break;
			case 'q': case 27: GetWindow()->PostMessage( M_QUIT ); return;
			default: return;
		}
		RevealControls();
	}
};

class Player : public Window
{
public:
	Screen *screen;
	Player( Rect frame, bool test ) : Window( frame, "video",
		"Silent video    |    Space pause    R restart    F fullscreen    Q quit", test ? WND_NO_BORDER : 0 )
	{
		screen = new Screen( GetBounds() );
		if( test ) screen->SetControls( VideoControls::Hidden );
		AddChild( screen );
		screen->MakeFocus();
		SetSizeLimits( Point( 79,47 ), Point( 4095,4095 ) );
	}

	void DesktopActivated( int, bool active ) override { screen->SetActive( active ); }
	bool OkToQuit() override
	{
		screen->Close();
		Application::GetInstance()->PostMessage( M_QUIT );
		return true;
	}
};

#define CHECK(x) do { if( !( x ) ) { printf( "video failure line %d\n", __LINE__ ); _exit( 1 ); } } while( 0 )

static int64_t now()
{
	timespec t;
	clock_gettime( CLOCK_MONOTONIC, &t );
	return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static VideoStats run( Player *win, const char *path, int frames, bool paced = false, bool server = true )
{
	VideoOptions options;
	options.frameLimit = frames;
	options.paced = paced;
	options.serverUpscale = server;
	system_info before, after;
	get_system_info( &before );
	auto start = now();
	win->Lock();
	auto v = win->screen;
	CHECK( v->Open( path, options ) == 0 );
	win->Unlock();
	bool done = v->WaitForEnd( 90 );
	auto stats = v->Stats();
	int64_t elapsed = now() - start, active = 0;
	get_system_info( &after );
	for( int i = 0; i < after.nCPUCount; ++i )
		active += after.asCPUInfo[i].nActiveTime - before.asCPUInfo[i].nActiveTime;
	int count = stats.displayed;
	printf( "video %s %s frames=%d fps=%.2f first_ms=%.2f rgb_ms=%.3f draw_ms=%.3f cpu=%.1f delta_KiB=%d "
	        "drop=%d rebase=%d size=%dx%d error=%d done=%d elapsed_ms=%.2f\n",
		paced ? "paced" : server ? "after" : "client", path, count, count * 1e6 / ( paced ? elapsed : stats.lastUs ),
		stats.firstUs / 1e3, stats.convertUs / ( stats.converted * 1e3 ), stats.drawUs / ( count * 1e3 ),
		100.0 * active / ( elapsed * after.nCPUCount ), ( before.nFreePages - after.nFreePages ) * 4,
		stats.dropped, stats.rebased, stats.width, stats.height, stats.error, done, elapsed / 1e3 );
	CHECK( done && !stats.error && count > 0 && count + stats.dropped == frames && stats.converted == count );
	CHECK( paced || count == frames );
	win->Lock();
	v->Close();
	win->Unlock();
	return stats;
}

static void overlayBench( Player *win, bool quick )
{
	auto v = win->screen;
	const char *names[] = { "hidden", "visible", "animated" };
	auto select = [&]( int mode ) {
		v->SetControls( mode == 1 ? VideoControls::Visible : VideoControls::Hidden );
		v->animate = mode == 2;
		v->step = 0;
	};
	for( bool full : { false, true } )
	{
		win->Lock();
		if( full )
		{
			IPoint size = Desktop().GetResolution();
			win->SetFrame( Rect( 0,0,size.x-1,size.y-1 ) );
		}
		auto bounds = win->GetBounds();
		printf( "overlay window=%dx%d\n", int( bounds.Width()+1 ), int( bounds.Height()+1 ) );
		// Prime the decoder and keep one picture for isolated paint timings.
		VideoOptions one;
		one.frameLimit = 1;
		one.paced = false;
		select( 0 );
		CHECK( v->Open( "/boot/hd.mp4", one ) == 0 );
		win->Unlock();
		CHECK( v->WaitForEnd( 30 ) && v->Stats().displayed == 1 );
		win->Lock();
		const int batch = quick ? 20 : 100;
		for( int pass = 0; pass < 3; ++pass )
		for( int i = 0; i < 3; ++i )
		{
			int mode = ( pass+i ) % 3;
			select( mode );
			v->Paint( bounds );
			v->step = 0;
			auto start = now();
			for( int j = 0; j < batch; ++j )
				v->Paint( bounds );
			auto elapsed = now() - start;
			printf( "overlay paint=%s pass=%d frames=%d us=%.2f\n", names[mode], pass, batch, double( elapsed )/batch );
			CHECK( v->GetDrawingMode() == DM_COPY && uint32_t( v->GetFgColor() ) == 0xff000000 );
		}
		v->Close();
		win->Unlock();

		for( int mode = 0; mode < 3; ++mode )
		{
			printf( "overlay playback=%s\n", names[mode] );
			win->Lock();
			select( mode );
			win->Unlock();
			run( win, "/boot/hd.mp4", quick ? 20 : 120 );
			run( win, "/boot/hd.mp4", quick ? 30 : 120, true );
			if( !quick )
				run( win, "/boot/fullhd.mp4", 60, true );
		}
		// Include timer-driven redraws under load as well as deterministic
		// transition samples. Start the reveal on the first decoded frame.
		puts( "overlay playback=automatic" );
		win->Lock();
		v->animate = false;
		v->SetControls( VideoControls::Automatic );
		v->autoReveal = true;
		win->Unlock();
		auto live = run( win, "/boot/hd.mp4", quick ? 30 : 120, true );
		printf( "overlay automatic_repaints=%d\n", live.repaints );
	}
	puts( "overlay passed" );
}

static void controls( Player *win )
{
	auto v = win->screen;
	{
		Playback decoder;
		PlaybackFrame frame;
		CHECK( decoder.Open( "/boot/variable.mp4" ) == 0 && decoder.Next( frame ) == 1 );
		auto picture = frame.Picture();
		CHECK( picture.matrix == VideoPicture::BT709 && picture.fullRange );
		CHECK( picture.chromaX == 128 && picture.chromaY == 128 );
		CHECK( picture.aspectNum == 4 && picture.aspectDen == 3 );
	}
	auto variable = run( win, "/boot/variable.mp4", 8, true );
	CHECK( variable.positionUs == 1000000 && variable.lastUs - variable.firstUs >= 950000 );
	CHECK( variable.width == 160 && variable.height == 96 );
	win->Lock();
	CHECK( v->Open( "/boot/broken.mp4" ) == 0 );
	win->Unlock();
	CHECK( v->WaitForEnd( 10 ) && v->Stats().error < 0 );
	win->Lock();
	CHECK( v->Open( "/boot/sample.mp4" ) == 0 );
	v->Pause( true );
	win->Unlock();
	usleep( 150000 );
	CHECK( !v->Stats().displayed );
	win->Lock();
	v->Pause( false );
	win->Unlock();
	usleep( 650000 );
	win->Lock();
	v->SetControls( VideoControls::Visible );
	v->Paint( v->GetBounds() );
	v->MouseDown( Point( 44,316 ), 1 );
	v->MouseUp( Point( 44,316 ), 1, nullptr );
	CHECK( v->paused && v->actions == 1 );
	v->actions = 0;
	auto paused = v->Stats();
	CHECK( paused.displayed && !paused.finished );
	// Exercise the shared controls in both guests. A drag invokes
	// exactly one seek, even if the pointer leaves the track.
	v->SetControls( VideoControls::Hidden );
	v->MouseDown( Point( 44,316 ), 1 );
	v->MouseUp( Point( 44,316 ), 1, nullptr );
	CHECK( !v->actions );
	v->SetControls( VideoControls::Visible );
	v->Paint( v->GetBounds() );
	v->MouseDown( Point( 160,316 ), 1 );
	v->MouseMove( Point( 320,316 ), MOUSE_INSIDE, 1, nullptr );
	v->Paint( v->GetBounds() );
	CHECK( !v->actions );
	v->MouseUp( Point( 320,316 ), 1, nullptr );
	CHECK( v->actions == 1 && v->target > 950000 && v->target < 1010000 );
	v->MouseDown( Point( 44,316 ), 1 );
	v->MouseUp( Point( 598,316 ), 1, nullptr );
	CHECK( v->actions == 1 );
	v->SetControls( VideoControls::Automatic );
	v->MouseMove( Point( 300,200 ), MOUSE_INSIDE, 0, nullptr );
	win->Unlock();
	usleep( 400000 );
	win->Lock();
	CHECK( v->ControlsReveal() == 1 );
	win->Unlock();
	usleep( 2700000 );
	win->Lock();
	CHECK( v->ControlsReveal() == 0 && v->Stats().displayed == paused.displayed );
	v->SetControls( VideoControls::Visible );
	puts( "overlay controls passed" );
	CHECK( v->Seek( 1000000 ) );
	win->SetFrame( Rect( 50,50,369,289 ) );
	v->Invalidate();
	win->Unlock();
	usleep( 250000 );
	CHECK( v->Stats().displayed == paused.displayed && v->Stats().repaints > paused.repaints );
	win->Lock();
	v->MouseDown( Point( 44,196 ), 1 );
	v->MouseUp( Point( 44,196 ), 1, nullptr );
	CHECK( !v->paused && v->actions == 2 );
	v->SetActive( false );
	win->Unlock();
	usleep( 100000 );
	CHECK( v->Stats().displayed == paused.displayed );
	win->Lock();
	v->SetActive( true );
	win->Hide();
	win->Unlock();
	usleep( 350000 );
	win->Lock();
	// Simulate a paint queued before Hide, while a picture is pending.
	v->Paint( v->GetBounds() );
	win->Unlock();
	CHECK( v->Stats().displayed == paused.displayed );
	win->Lock();
	win->Show();
	win->Unlock();
	auto other = new Player( Rect( 240,90,559,329 ), true );
	CHECK( other->screen->Open( "/boot/sample.mp4" ) == 0 );
	other->Show();
	CHECK( v->WaitForEnd( 15 ) && v->Stats().positionUs >= 1900000 && !v->Stats().error );
	CHECK( other->screen->WaitForEnd( 15 ) && other->screen->Stats().displayed > 1 );
	other->Lock();
	other->screen->Close();
	other->Hide();
	other->Unlock();
	win->Lock();
	v->MouseDown( Point( 276,196 ), 1 );
	v->MouseUp( Point( 276,196 ), 1, nullptr );
	CHECK( v->full && v->actions == 3 );
	v->Close();
	win->Unlock();
	auto stats = run( win, "/boot/hd.mp4", 6 );
	CHECK( stats.width > 320 );
	win->Lock();
	v->KeyDown( "f", "", 0 );
	CHECK( v->Open( "/boot/hd.mp4" ) == 0 );
	win->Unlock();
	usleep( 90000 );
	win->Lock();
	v->Close();
	CHECK( v->Open( "/boot/sample.mp4" ) == 0 );
	v->Pause( true );
	win->Sync();
	win->Unlock();
	// Only run --check on the disposable test desktop.
	CHECK( Desktop().MinimizeAll() == 1 );
	win->Lock();
	v->Pause( false );
	win->Unlock();
	usleep( 450000 );
	auto hidden = v->Stats();
	CHECK( hidden.displayed == 0 && hidden.converted <= 1 );
	win->Lock();
	win->MakeFocus();
	win->Unlock();
	CHECK( v->WaitForEnd( 12 ) && v->Stats().displayed > 1 );
	win->Lock();
	CHECK( !v->Seek( 0 ) );
	v->Close();
	win->Unlock();
	puts( "controls passed" );
}

int main( int argc, char **argv )
{
	setvbuf( stdout, nullptr, _IOLBF, 0 );
	if( argc != 2 )
	{
		puts( "videotest FILE | --check | --quick | --bench | --overlay | --overlay-quick" );
		return 1;
	}
	auto app = new Application( "application/x-vnd.syllable-silent-video" );
	bool quick = !strcmp( argv[1], "--quick" ), check = !strcmp( argv[1], "--check" );
	bool shortOverlay = !strcmp( argv[1], "--overlay-quick" );
	bool overlay = shortOverlay || !strcmp( argv[1], "--overlay" );
	bool test = overlay || quick || check || !strcmp( argv[1], "--bench" );
	auto win = new Player( home, test );
	if( !test )
	{
		win->screen->file = argv[1];
		CHECK( win->screen->Open( argv[1] ) == 0 );
		win->Show();
		puts( "player ready" );
		app->Run();
		return 0;
	}
	app->Unlock(); // In manual mode main waits instead of entering Application::Run.
	win->Show();
	usleep( 250000 );
	if( check )
		controls( win );
	else if( overlay )
		overlayBench( win, shortOverlay );
	else
	{
		run( win, "/boot/sd.mp4", 48 );
		run( win, "/boot/hd.mp4", quick ? 18 : 120 );
		run( win, "/boot/fullhd.mp4", quick ? 12 : 60 );
		run( win, "/boot/uhd.mp4", quick ? 3 : 12 );
		run( win, "/boot/sample.mp4", 24 );
		run( win, "/boot/sample.mp4", 24, false, false );
		run( win, "/boot/sd.mp4", 48, true );
		run( win, "/boot/hd.mp4", quick ? 30 : 120, true );
		run( win, "/boot/fullhd.mp4", quick ? 15 : 60, true );
		run( win, "/boot/fast.mp4", quick ? 15 : 120, true );
		win->Lock();
		IPoint size = Desktop().GetResolution();
		int scale = std::min( 80, std::min( size.x/16, size.y/9 ) );
		win->SetFrame( Rect( 0,0,16*scale-1,9*scale-1 ) );
		win->Unlock();
		usleep( 100000 );
		printf( "presentation %dx%d\n", 16*scale, 9*scale );
		run( win, "/boot/hd.mp4", quick ? 12 : 120 );
		run( win, "/boot/fullhd.mp4", quick ? 9 : 60 );
		if( !quick )
		{
			run( win, "/boot/hd.mp4", 120, true );
			run( win, "/boot/fullhd.mp4", 60, true );
			run( win, "/boot/fast.mp4", 120, true );
		}
	}
	puts( "video passed" );
	_exit( 0 );
}
