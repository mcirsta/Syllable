/* Off-image player and manual end-to-end checks. */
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
#include <memory>
#include <vector>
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
	bool measure = false;
	int64_t measured = -1;
	std::vector<int64_t> skew;
	int step = 0;
	int actions = 0;
	int64_t target = -1;

	void PaintOverlay( const VideoOverlayFrame &frame ) override
	{
		if( measure && measured != frame.positionUs )
		{
			measured = frame.positionUs;
			skew.push_back( Stats().audio.timeUs - frame.positionUs );
		}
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
			GetWindow()->SetTitle( "Video    M mute    +/- volume    |    Space pause    R restart    F fullscreen    Q quit" );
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
			case 'm': Volume( Stats().volume, !Stats().muted ); break;
			case '+': case '=': Volume( Stats().volume+5, false ); break;
			case '-': Volume( Stats().volume-5, false ); break;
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
		"Video    M mute    +/- volume    |    Space pause    R restart    F fullscreen    Q quit", test ? WND_NO_BORDER : 0 )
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
	options.audio = false; // stable silent reference, even on an HDA machine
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
	CHECK( v->ControlsReveal() == 0 && v->Stats().displayed == paused.displayed+1 );
	paused = v->Stats();
	CHECK( paused.paused && paused.positionUs == 1000000 );
	v->SetControls( VideoControls::Visible );
	puts( "overlay controls passed" );
	CHECK( v->Seek( 750000 ) );
	win->SetFrame( Rect( 50,50,369,289 ) );
	v->Invalidate();
	win->Unlock();
	for( int i = 0; i < 200 && v->Stats().displayed == paused.displayed; ++i )
		usleep( 10000 );
	CHECK( v->Stats().displayed == paused.displayed+1 && v->Stats().repaints > paused.repaints );
	CHECK( v->Stats().positionUs == 750000 && v->Stats().paused );
	paused = v->Stats();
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

// Test-only bounded output with a deliberately fast clock. A player
// following wall time instead of played samples accumulates 20 ms/s.
class TestOutput : public AudioOutput
{
	int64_t start = 0, held = 0, submitted = 0;
	static constexpr int speed = 48960;
	bool running = false;
public:
	int peak = 0;
	bool stereo = true;
	int Open( int ) override { Flush(); return 48000; }
	int Flush() override
	{
		start = held = submitted = peak = 0;
		running = false;
		stereo = true;
		return 0;
	}
	int Pause( bool paused ) override
	{
		if( paused && running )
		{
			held = now() - start;
			running = false;
		}
		else if( !paused && !running && submitted )
		{
			start = now() - held;
			running = true;
		}
		return 0;
	}
	int Position( AudioPosition &pos ) override
	{
		int64_t t = now();
		int64_t played = std::min( submitted, ( running ? t-start : held ) * speed/1000000 );
		pos = { uint64_t( played ), t, uint32_t( submitted-played ), 0, running };
		return 0;
	}
	int Write( const int16_t *pcm, int frames ) override
	{
		for( int i = 0; i < frames; ++i )
		{
			peak = std::max( peak, std::abs( int( pcm[i*2] ) ) );
			stereo &= pcm[i*2] == pcm[i*2+1];
		}
		submitted += frames;
		if( !running )
			Pause( false );
		auto delay = start + ( submitted-2048 ) * 1000000 / speed - now();
		if( delay > 0 )
			usleep( delay );
		return 0;
	}
	int Drain() override
	{
		held = ( submitted * 1000000 + speed-1 ) / speed;
		auto delay = start + held - now();
		if( delay > 0 )
			usleep( delay );
		running = false;
		return 0;
	}
	void Close() override {}
};

static void audioChecks( Player *win, AudioOutput *sink )
{
	TestOutput test;
	AudioSession audio;
	for( int gain : { 100, 50, 0 } )
	{
		audio.Volume( gain ? gain : 100, !gain );
		CHECK( audio.Open( "/boot/mono.m4a", &test ) == 0 && audio.WaitForEnd( 6 ) );
		auto s = audio.Stats();
		printf( "mono gain=%d peak=%d frames=%llu error=%d\n", gain, test.peak, (unsigned long long)s.played, s.error );
		CHECK( s.played == 24000 && !s.error && test.stereo && test.peak >= gain*30 && test.peak <= gain*55 );
		audio.Close();
	}
	audio.Volume( 100, false );
	if( !sink )
	{
		CHECK( audio.Open( "/boot/mono.m4a" ) == 0 && audio.WaitForEnd( 6 ) );
		auto mono = audio.Stats();
		printf( "mono output rate=%d frames=%llu\n", mono.rate, (unsigned long long)mono.played );
		CHECK( !mono.error && mono.played == uint64_t( mono.rate/2 ) );
		audio.Close();
	}
	CHECK( audio.Open( "/boot/sample.m4a", sink, true ) == 0 );
	usleep( 60000 );
	CHECK( !audio.Stats().played );
	audio.Pause( false );
	usleep( 350000 );
	audio.Pause( true );
	usleep( 90000 );
	auto a = audio.Stats();
	usleep( 90000 );
	CHECK( a.played && a.paused && audio.Stats().played == a.played );
	CHECK( audio.Seek( 750000, true ) == 0 );
	CHECK( audio.Stats().timeUs == 750000 );
	audio.Pause( false );
	CHECK( audio.WaitForEnd( 6 ) );
	a = audio.Stats();
	printf( "audio seek end=%lld frames=%llu error=%d\n", (long long)a.timeUs, (unsigned long long)a.played, a.error );
	CHECK( !a.error && a.played == 60000 && !a.queued );
	audio.Close();

	auto v = win->screen;
	VideoOptions options;
	options.output = sink;
	win->Lock();
	v->SetControls( VideoControls::Visible );
	CHECK( v->Open( "/boot/sample.mp4", options ) == 0 );
	win->Unlock();
	usleep( 700000 );
	win->Lock();
	auto before = v->Stats();
	CHECK( before.displayed && before.audio.played );
	v->Paint( v->GetBounds() );
	v->MouseDown( Point( 320,333 ), 1 );
	v->MouseUp( Point( 320,333 ), 1, nullptr );
	CHECK( v->Stats().muted );
	v->KeyDown( "-", "", 0 );
	CHECK( v->Stats().volume == 95 && !v->Stats().muted );
	v->KeyDown( "+", "", 0 );
	v->SetActive( false );
	win->Unlock();
	usleep( 300000 );
	auto hidden = v->Stats();
	CHECK( hidden.audio.timeUs > before.audio.timeUs+200000 && hidden.displayed == before.displayed );
	win->Lock();
	v->SetActive( true );
	v->Pause( true );
	CHECK( v->Seek( 300000 ) && v->Seek( 1000000 ) );
	win->Unlock();
	usleep( 150000 );
	win->Lock();
	v->Pause( false );
	win->Unlock();
	CHECK( v->WaitForEnd( 12 ) );
	auto end = v->Stats();
	printf( "video seek end=%lld audio=%lld played=%llu errors=%d,%d\n", (long long)end.positionUs,
	        (long long)end.audio.timeUs, (unsigned long long)end.audio.played, end.error, end.audio.error );
	CHECK( !end.error && !end.audio.error && end.audio.played == 48000 && end.positionUs >= 1900000 );
	win->Lock();
	v->Close();
	v->SetControls( VideoControls::Hidden );
	win->Unlock();
	// Both orders of stream completion, including the hand-off from
	// device time to the monotonic clock when audio ends first.
	for( auto path : { "/boot/short-a.mp4", "/boot/short-v.mp4" } )
	{
		auto start = now();
		win->Lock();
		CHECK( v->Open( path, options ) == 0 );
		win->Unlock();
		CHECK( v->WaitForEnd( 12 ) );
		auto s = v->Stats();
		printf( "tail %s audio=%lld video=%lld duration=%lld\n", path, (long long)s.audio.timeUs,
		        (long long)s.positionUs, (long long)( now()-start ) );
		CHECK( !s.error && !s.audio.error && s.audio.finished && now()-start >= 1850000 );
		if( !strcmp( path, "/boot/short-a.mp4" ) )
			CHECK( s.audio.timeUs < 1100000 && s.positionUs > 1900000 );
		else
			CHECK( s.audio.timeUs == 2000000 && s.positionUs < 1200000 );
		win->Lock();
		v->Close();
		win->Unlock();
	}
	puts( "audio controls passed" );
}

static void avBench( Player *win, bool device, bool extended, bool mixed )
{
	TestOutput test;
	std::unique_ptr<AudioOutput> shared( mixed ? AudioOutput::Shared( "/run/audio-test" ) : nullptr );
	AudioOutput *sink = device ? nullptr : mixed ? shared.get() : &test;
	audioChecks( win, sink );
	auto v = win->screen;
	for( const char *path : { "/boot/sample.mp4", "/boot/hd.mp4", "/boot/fullhd.mp4", "/boot/long.mp4" } )
	{
		bool simple = !strcmp( path, "/boot/sample.mp4" ), longer = !strcmp( path, "/boot/long.mp4" );
		if( longer && !extended )
			continue;
		for( bool audible : { false, true } )
		{
			if( longer && !audible )
				continue;
			VideoOptions options;
			options.audio = audible;
			options.output = sink;
			system_info before, after;
			get_system_info( &before );
			int64_t start = now();
			win->Lock();
			v->measure = audible;
			v->skew.clear();
			v->measured = -1;
			CHECK( v->Open( path, options ) == 0 );
			win->Unlock();
			CHECK( v->WaitForEnd( longer ? 210 : 90 ) );
			int64_t elapsed = now() - start, active = 0;
			get_system_info( &after );
			auto s = v->Stats();
			win->Lock();
			v->measure = false;
			v->Close();
			win->Unlock();
			for( int i = 0; i < after.nCPUCount; ++i )
				active += after.asCPUInfo[i].nActiveTime - before.asCPUInfo[i].nActiveTime;
			int64_t last = v->skew.empty() ? 0 : v->skew.back();
			for( auto &us : v->skew )
				us = std::abs( us );
			std::sort( v->skew.begin(), v->skew.end() );
			int64_t p95 = v->skew.empty() ? 0 : v->skew[( v->skew.size()*95-1 )/100];
			printf( "av %s %s shown=%d dropped=%d cpu=%.1f elapsed_ms=%.1f first_ms=%.1f p95_us=%lld last_us=%lld "
			        "played=%llu underruns=%u error=%d,%d\n", audible ? ( device ? "hda" : mixed ? "mixed" : "timed" ) : "silent",
			        path, s.displayed, s.dropped, 100.0*active/(elapsed*after.nCPUCount), elapsed/1e3, s.firstUs/1e3,
			        (long long)p95, (long long)last, (unsigned long long)s.audio.played, s.audio.underruns, s.error, s.audio.error );
			CHECK( !s.error && s.displayed && !s.audio.error );
			if( audible )
			{
				CHECK( s.audio.played == ( longer ? 5760000 : 96000 ) && !s.audio.queued && !s.rebased );
				if( simple || longer )
					CHECK( !s.audio.underruns && p95 <= 41667 && v->skew.size() >= 40 );
			}
		}
	}
	puts( "av passed" );
}

int main( int argc, char **argv )
{
	setvbuf( stdout, nullptr, _IOLBF, 0 );
	if( argc != 2 )
	{
		puts( "videotest FILE | --check | --quick | --bench | --overlay | --overlay-quick | --mixed | --av | --hda | --av-long | --hda-long" );
		return 1;
	}
	auto app = new Application( "application/x-vnd.syllable-video" );
	bool quick = !strcmp( argv[1], "--quick" ), check = !strcmp( argv[1], "--check" );
	bool shortOverlay = !strcmp( argv[1], "--overlay-quick" );
	bool overlay = shortOverlay || !strcmp( argv[1], "--overlay" );
	bool device = !strcmp( argv[1], "--hda" ) || !strcmp( argv[1], "--hda-long" );
	bool mixed = !strcmp( argv[1], "--mixed" );
	bool av = mixed || device || !strcmp( argv[1], "--av" ) || !strcmp( argv[1], "--av-long" );
	bool test = av || overlay || quick || check || !strcmp( argv[1], "--bench" );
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
	if( av )
		avBench( win, device, strstr( argv[1], "-long" ), mixed );
	else if( check )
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
