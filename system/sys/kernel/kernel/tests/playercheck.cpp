/* Off-image only. Use MediaPlayer's actual window with the guest device
 * or mixcheck's private clock. Timing assertions stay out of CTest. */
#include "MediaPlayer.h"
#include <syllable/sysinfo.h>
#include <syllable/threads.h>
#include <signal.h>
#include <sys/mman.h>
#include <util/application.h>
#include <gui/desktop.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <unistd.h>

using namespace os;
using namespace std::chrono;
#define CHECK(test) do { if( !(test) ) { printf( "player failure line %d: %s\n", __LINE__, #test ); _exit( 1 ); } } while( 0 )

struct Locked
{
	MPWindow *win;
	Locked( MPWindow *w ) : win( w ) { CHECK( !win->Lock() ); }
	~Locked() { win->Unlock(); }
};

static int64_t now() { return duration_cast<microseconds>( steady_clock::now().time_since_epoch() ).count(); }

template<class Test>
static void expect( Test ok, int line )
{
	auto limit = now()+8000000;
	while( !ok() )
	{
		if( now() >= limit )
		{
			printf( "player timeout line %d\n", line );
			_exit( 1 );
		}
		usleep( 10000 );
	}
}
#define EXPECT(test) expect( [&]{ return (test); }, __LINE__ )

static void controls( MPWindow *win )
{
	auto view = win->screen;
	{
		Locked lock( win );
		win->Files( { "/boot/multi.mkv" } );
	}
	EXPECT( view->Stats().displayed > 0 || view->Stats().finished );
	if( !view->Stats().displayed )
	{
		auto s = view->Stats();
		printf( "player startup error=%d,%d converted=%d dropped=%d\n", s.error, s.audio.error, s.converted, s.dropped );
		_exit( 1 );
	}
	auto info = view->Info();
	CHECK( info.video == 0 && info.audio == 1 && info.tracks.size() == 3 );
	CHECK( info.tracks[2].language == "deu" && info.title == "Syllable tracks" && info.durationUs > 1900000 );
	{
		Locked lock( win );
		win->Command( PickTrack, 2 );
	}
	EXPECT( view->Info().audio == 2 && view->Stats().audio.played > 0 );
	{
		Locked lock( win );
		view->KeyDown( " ", "", 0 );
		view->KeyDown( "-", "", 0 );
		view->KeyDown( "m", "", 0 );
		CHECK( view->Stats().paused && view->Stats().muted && view->Stats().volume == 95 );
		auto saved = win->GetFrame();
		view->MouseDown( Point( 40,40 ), 1 );
		view->MouseDown( Point( 40,40 ), 1 );
		CHECK( win->GetFlags() & WND_NO_BORDER );
		view->KeyDown( "\033", "", 0 );
		CHECK( win->GetFrame() == saved && !( win->GetFlags() & WND_NO_BORDER ) );
		view->KeyDown( "+", "", 0 );
		for( int i = 1; i <= 20; ++i )
			CHECK( view->Seek( i*50000 ) );
	}
	auto previewStart = now();
	EXPECT( view->Stats().positionUs >= 1000000 );
	auto preview = view->Stats();
	CHECK( preview.paused && preview.positionUs < 1100000 );
	printf( "preview latency_ms=%.1f pts=%lld\n", ( now()-previewStart )/1e3, (long long)preview.positionUs );
	usleep( 160000 );
	CHECK( view->Stats().displayed == preview.displayed && view->Stats().audio.played == preview.audio.played );
	{
		Locked lock( win );
		win->Command( PickTrack, 1 );
	}
	EXPECT( view->Info().audio == 1 && view->Stats().displayed );
	CHECK( view->Stats().paused && view->Stats().positionUs >= preview.positionUs && !view->Stats().audio.played );
	{
		Locked lock( win );
		view->KeyDown( " ", "", 0 );
	}
	CHECK( view->WaitForEnd( 8 ) && !view->Stats().error );
	{
		Locked lock( win );
		Message drop( M_SIMPLE_DATA );
		drop.AddString( "file/path", "/boot/sample.m4a" );
		drop.AddString( "file/path", "/boot/sample.mkv" );
		view->MouseUp( Point(), 1, &drop );
	}
	EXPECT( view->Stats().audioOnly && view->Stats().audio.played );
	{
		Locked lock( win );
		CHECK( !view->Stats().converted && win->GetFrame().Height() < 200 );
		win->Command( TogglePlay );
		CHECK( view->Seek( 1200000 ) );
		win->Command( TogglePlay );
	}
	EXPECT( view->Info().video == 0 && view->Stats().displayed > 0 );
	{
		Locked lock( win );
		win->Command( PreviousFile );
		win->Command( NextFile );
		win->Command( PreviousFile );
	}
	EXPECT( view->Stats().audioOnly && view->Stats().audio.played );
	{
		Locked lock( win );
		CHECK( view->ControlsReveal() == 1 );
		win->Command( StopPlay );
	}
	EXPECT( view->Stats().finished );
	{
		Locked lock( win );
		win->Command( Replay );
	}
	EXPECT( view->Stats().audioOnly && view->Stats().audio.played );
	{
		Locked lock( win );
		win->Files( { "/boot/broken.mp4" } );
	}
	EXPECT( view->Stats().finished && view->Stats().error );
	puts( "player tracks, metadata, keys, resize, seek, drop, playlist, replacement and errors passed" );
}

static void replacement( MPWindow *win )
{
	auto view = win->screen;
	{
		Locked lock( win );
		for( int i = 0; i < 10; ++i )
			win->Files( { i%2 ? "/boot/broken.mp4" : "/boot/h-long.mp4" } );
		win->Files( { "/boot/h-switch.mkv" } );
	}
	EXPECT( view->Info().audio == 3 && view->Stats().displayed );
	{
		Locked lock( win );
		view->Pause( true );
		CHECK( view->Seek( 700000 ) );
	}
	EXPECT( view->Stats().positionUs >= 700000 && view->Stats().positionUs < 800000 );
	auto at = view->Stats().positionUs;
	{
		Locked lock( win );
		win->Command( PickTrack, 1 );
	}
	EXPECT( view->Info().video == 1 && view->Stats().displayed );
	auto s = view->Stats();
	CHECK( s.paused && !s.audio.played && s.positionUs >= at && s.positionUs < at+50000 );
	{
		Locked lock( win );
		view->Close();
	}
	puts( "replacement and paused video switch passed" );
}

static void bench( MPWindow *win, const char *path )
{
	auto view = win->screen;
	system_info before, during, after;
	get_system_info( &before );
	auto start = now();
	{
		Locked lock( win );
		win->Files( { path } );
	}
	usleep( 800000 );
	{
		Locked lock( win );
		CHECK( view->GetBounds().Width() == 639 && view->GetBounds().Height() == 359 );
	}
	get_system_info( &during );
	CHECK( view->WaitForEnd( 30 ) );
	auto elapsed = now()-start;
	get_system_info( &after );
	auto s = view->Stats();
	int64_t active = 0;
	for( int i = 0; i < after.nCPUCount; ++i )
		active += after.asCPUInfo[i].nActiveTime-before.asCPUInfo[i].nActiveTime;
	printf( "player %s shown=%d dropped=%d cpu=%.1f elapsed_ms=%.1f first_ms=%.1f delta_KiB=%d played=%llu underruns=%u error=%d,%d\n",
	        path, s.displayed, s.dropped, 100.*active/(elapsed*after.nCPUCount), elapsed/1e3, s.firstUs/1e3,
	        4*(before.nFreePages-during.nFreePages), (unsigned long long)s.audio.played,
	        s.audio.underruns, s.error, s.audio.error );
	CHECK( s.displayed && !s.error && !s.audio.error && s.audio.played == 96000 && !s.audio.queued );
	if( !strcmp( path, "/boot/sample.mp4" ) )
		CHECK( s.displayed >= 40 && !s.audio.underruns );
}

static void companion( bool timed, int seconds, AudioPosition *result )
{
	std::unique_ptr<AudioOutput> out( AudioOutput::Shared( timed ? "/run/audio-test" : "/run/audio" ) );
	CHECK( out );
	int rate = out->Open( 48000 );
	CHECK( rate == 44100 || rate == 48000 );
	int16_t silence[1024]{};
	for( int left = rate*seconds; left > 0; )
	{
		int count = std::min( left, 512 );
		CHECK( !out->Write( silence, count ) );
		left -= count;
	}
	CHECK( !out->Drain() && !out->Position( *result ) );
	CHECK( !result->queued && result->played == unsigned( rate*seconds ) );
}

// Sample from the off-image test process only. Measure the age of the
// visible frame on the audio timeline, including normal frame hold time.
static void sustained( MPWindow *win, int seconds, bool timed, bool soak )
{
	auto view = win->screen;
	system_info before, sample;
	get_system_info( &before );
	auto start = now();
	{
		Locked lock( win );
		win->Files( { seconds == 30 ? "/boot/h-hd.mp4" : "/boot/h-long.mp4" } );
	}
	int peak = 0, first = -1, last = -1;
	int64_t worst = 0, begin = 0, end = 0;
	int nb = 0, ne = 0, firstCache = 0, lastCache = 0;
	std::thread peers[2];
	AudioPosition results[2];
	for( ;; )
	{
		auto s = view->Stats();
		get_system_info( &sample );
		int used = 4*( before.nFreePages - sample.nFreePages );
		peak = std::max( peak, used );
		if( s.finished )
			break;
		if( s.displayed && s.audio.started && !s.audio.finished )
		{
			if( soak && !peers[0].joinable() && s.audio.played )
				for( int i = 0; i < 2; ++i )
					peers[i] = std::thread( companion, timed, seconds, &results[i] );
			auto age = s.audio.timeUs - s.positionUs;
			auto sec = s.audio.timeUs / 1000000;
			worst = std::max( worst, std::abs( age ) );
			if( sec >= 3 && sec < 8 )
			{
				begin += age;
				++nb;
				first = used;
				firstCache = sample.nBlockCacheSize;
			}
			if( sec >= seconds-6 && sec < seconds-1 )
			{
				end += age;
				++ne;
				last = used;
				lastCache = sample.nBlockCacheSize;
			}
		}
		CHECK( now()-start < seconds*6000000LL );
		usleep( 50000 );
	}
	auto elapsed = now()-start;
	auto s = view->Stats();
	int64_t active = 0;
	for( int i = 0; i < before.nCPUCount; ++i )
		active += sample.asCPUInfo[i].nActiveTime-before.asCPUInfo[i].nActiveTime;
	printf( "sustained seconds=%d shown=%d dropped=%d cpu=%.1f elapsed_ms=%.1f first_ms=%.1f "
	        "peak_KiB=%d early_KiB=%d late_KiB=%d age_ms=%.1f,%.1f worst_ms=%.1f played=%llu underruns=%u error=%d,%d\n",
	        seconds, s.displayed, s.dropped, 100.*active/(elapsed*sample.nCPUCount), elapsed/1e3, s.firstUs/1e3,
	        peak, first, last, nb ? begin/1e3/nb : -1., ne ? end/1e3/ne : -1., worst/1e3,
	        (unsigned long long)s.audio.played, s.audio.underruns, s.error, s.audio.error );
	CHECK( s.displayed && !s.error && !s.audio.error && s.audio.rate > 0 && s.audio.played == seconds*unsigned( s.audio.rate ) && !s.audio.queued );
	if( soak )
	{
		CHECK( nb && ne );
		for( int i = 0; i < 2; ++i )
		{
			CHECK( peers[i].joinable() );
			peers[i].join();
			CHECK( results[i].played == s.audio.played );
			auto &pos = results[i];
			printf( "companion %d played=%llu underruns=%u starved=%u\n", i,
			        (unsigned long long)pos.played, pos.underruns, pos.events.starvations );
		}
		int cache = ( lastCache-firstCache )/1024;
		printf( "soak passed drift_ms=%.1f growth_KiB=%d cache_KiB=%d other_KiB=%d starved=%u recoveries=%u\n",
		        ( end/double( ne )-begin/double( nb ) )/1e3, last-first, cache, last-first-cache,
		        s.audio.events.starvations, s.audio.recoveries );
	}
	Locked lock( win );
	view->Close();
}

static void cycles( MPWindow *win, int count )
{
	auto view = win->screen;
	system_info before, sample;
	int64_t total = 0, slowest = 0;
	for( int i = 1; i <= count; ++i )
	{
		{
			Locked lock( win );
			win->Files( { "/boot/multi.mkv" } );
		}
		EXPECT( view->Stats().displayed && view->Stats().audio.played && !view->Stats().finished );
		auto start = now();
		{
			Locked lock( win );
			CHECK( view->Seek( 900000 ) );
		}
		EXPECT( view->Stats().positionUs >= 900000 && !view->Stats().finished );
		auto elapsed = now()-start;
		total += elapsed;
		slowest = std::max( slowest, elapsed );
		{
			Locked lock( win );
			win->Command( PickTrack, 2 );
		}
		EXPECT( view->Info().audio == 2 && view->Stats().displayed && view->Stats().audio.played );
		{
			Locked lock( win );
			view->Close();
		}
		get_system_info( &sample );
		if( i == 1 )
			before = sample;
		if( i == 1 || i%10 == 0 )
			printf( "cycles n=%d seek_ms=%.1f max_ms=%.1f retained_KiB=%d cache_KiB=%d\n",
			        i, total/1e3/i, slowest/1e3, 4*( before.nFreePages-sample.nFreePages ),
			        ( sample.nBlockCacheSize-before.nBlockCacheSize )/1024 );
	}
}

// Disposable 512 MiB guests. Stop well above the page-out threshold.
// Check actual residency as well as a bounded video working set.
static void pressure( MPWindow *win )
{
	auto view = win->screen;
	system_info sample;
	auto freeKiB = [&] {
		get_system_info( &sample );
		return sample.nFreePages*4;
	};
	int before = freeKiB();
	constexpr int chunk = 4096;
	std::vector<void *> blocks;
	while( blocks.size() < 96 && freeKiB() >= 65536+chunk )
	{
		auto block = mmap( nullptr, chunk*1024, PROT_READ | PROT_WRITE,
		                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0 );
		CHECK( block != MAP_FAILED );
		blocks.push_back( block );
	}
	int low = freeKiB(), peak = 0;
	CHECK( low <= 128*1024 && before-low >= 128*1024 );
	{
		Locked lock( win );
		win->Files( { "/boot/h-hd.mp4" } );
	}
	EXPECT( view->Stats().displayed && view->Stats().audio.played );
	for( int pass = 0; pass < 4; ++pass )
	{
		auto previous = view->Stats();
		{
			Locked lock( win );
			win->Command( ToggleFull );
		}
		EXPECT( view->Stats().displayed >= previous.displayed+2 &&
		        view->Stats().audio.played > previous.audio.played &&
		        ( pass%2 ? view->Stats().width == 640 : view->Stats().width > 640 ) );
		auto s = view->Stats();
		CHECK( !s.error && !s.audio.error && s.width <= 1920 && s.height <= 1080 );
		peak = std::max( peak, low-freeKiB() );
	}
	auto played = view->Stats().audio;
	for( auto block : blocks )
		CHECK( !munmap( block, chunk*1024 ) );
	int restored = freeKiB();
	printf( "pressure held_KiB=%u free_KiB=%d,%d,%d sampled_peak_KiB=%d gaps=%u\n",
	        unsigned( blocks.size() )*chunk, before, low, restored, peak, played.underruns );
	CHECK( peak < 48*1024 && restored >= before-48*1024 );
	EXPECT( view->Stats().audio.played > played.played );
	{
		Locked lock( win );
		win->Files( { "/boot/sample.mp4" } );
	}
	// Load retires the HD worker asynchronously. Its completion cannot
	// stand in for the end of the new two-second clip.
	EXPECT( view->Info().durationUs > 0 && view->Info().durationUs < 3000000 &&
	        view->Stats().displayed && view->Stats().audio.played );
	CHECK( view->WaitForEnd( 10 ) );
	auto done = view->Stats();
	CHECK( !done.error && !done.audio.error && done.displayed && done.audio.finished && !done.audio.queued );
	puts( "pressure recovery passed" );
}

class CheckWindow : public MPWindow
{
	std::atomic<bool> active{ true };
public:
	using MPWindow::MPWindow;
	void DesktopActivated( int desktop, bool value ) override
	{
		MPWindow::DesktopActivated( desktop, value );
		active = value;
	}
	void Switch( const Desktop &target, bool visible )
	{
		CHECK( target.Activate() );
		EXPECT( active == visible && Desktop().GetDesktop() == target.GetDesktop() );
	}
};

static void transitions( CheckWindow *win, Settings &settings, bool timed )
{
	auto v = win->screen;
	{
		Locked lock( win );
		win->Files( { "/boot/h-hd.mp4" } );
	}
	EXPECT( v->Stats().displayed > 1 && v->Stats().audio.played > 10000 );
	auto initial = v->Stats();
	std::unique_ptr<AudioOutput> stream( timed ? AudioOutput::Shared( "/run/audio-test" ) : nullptr );
	auto other = new MPWindow( Rect( 30,440,669,619 ), settings, stream.get() );
	other->Show();
	{
		Locked lock( other );
		other->Files( { "/boot/sample.m4a" } );
	}
	EXPECT( other->screen->Stats().audio.played && !other->screen->Stats().finished );
	auto joined = v->Stats();
	CHECK( joined.audio.device == other->screen->Stats().audio.device );
	auto startResize = now();
	int64_t geometry = -1, paint = -1, cached = -1;
	VideoStats before;
	{
		Locked lock( win );
		win->MakeFocus();
		before = v->Stats();
		win->ResizeBy( -120,-60 );
	}
	// One deadline for layout, painting and a new picture. A cached
	// repaint is useful feedback but cannot satisfy frame progress.
	for( ;; )
	{
		VideoStats s;
		int w, h;
		{
			Locked lock( win );
			w = v->GetBounds().Width()+1;
			h = v->GetBounds().Height()+1;
			s = v->Stats();
		}
		auto elapsed = now()-startResize;
		if( w == 520 && h == 300 && geometry < 0 )
			geometry = elapsed;
		if( geometry >= 0 && cached < 0 && s.repaints > before.repaints )
			cached = elapsed;
		if( geometry >= 0 && paint < 0 && ( cached >= 0 || s.displayed > before.displayed ) )
			paint = elapsed;
		bool fresh = geometry >= 0 && s.displayed > before.displayed && s.width == 520 && s.positionUs > before.positionUs;
		if( fresh || elapsed >= 8000000 || s.finished || s.error || s.audio.error )
		{
			printf( "resize geometry_us=%lld paint_us=%lld cached_us=%lld fresh_us=%lld view=%dx%d "
			        "raster=%dx%d converted=%d dropped=%d pts=%lld audio=%lld error=%d,%d\n",
			        (long long)geometry, (long long)paint, (long long)cached, (long long)( fresh ? elapsed : -1 ),
			        w, h, s.width, s.height, s.converted-before.converted, s.dropped-before.dropped,
			        (long long)s.positionUs, (long long)s.audio.timeUs, s.error, s.audio.error );
			CHECK( fresh && !s.error && !s.audio.error );
			break;
		}
		usleep( 10000 );
	}
	Rect saved;
	{
		Locked lock( win );
		saved = win->GetFrame();
		win->Command( ToggleFull );
		CHECK( win->GetFlags() & WND_NO_BORDER );
	}
	EXPECT( v->Stats().width > 520 && v->Stats().audio.played > joined.audio.played );
	Desktop home;
	Desktop away( home.GetDesktop() == 0 ? 1 : 0 );
	win->Switch( away, false );
	auto background = v->Stats();
	usleep( 300000 );
	auto hidden = v->Stats();
	CHECK( hidden.audio.played > background.audio.played && hidden.displayed == background.displayed );
	CHECK( hidden.playbackUs == hidden.audio.timeUs && hidden.playbackUs > hidden.positionUs );
	win->Switch( home, true );
	EXPECT( v->Stats().displayed > hidden.displayed && v->Stats().positionUs > background.positionUs );
	{
		Locked lock( win );
		CHECK( win->GetFlags() & WND_NO_BORDER );
		win->Command( ToggleFull );
		CHECK( win->GetFrame() == saved && !( win->GetFlags() & WND_NO_BORDER ) );
	}
	CHECK( other->screen->WaitForEnd( 10 ) );
	auto peer = other->screen->Stats().audio;
	CHECK( !peer.error && peer.rate == initial.audio.rate && peer.played == 2u*peer.rate && !peer.queued );
	{
		Locked lock( other );
		other->screen->Close();
		other->Hide();
	}
	CHECK( Desktop().MinimizeAll() >= 1 );
	usleep( 120000 );
	auto minimized = v->Stats();
	usleep( 250000 );
	auto later = v->Stats();
	CHECK( later.audio.played > minimized.audio.played && later.converted <= minimized.converted+1 );
	{
		Locked lock( win );
		win->MakeFocus();
	}
	EXPECT( v->Stats().displayed > later.displayed && v->Stats().positionUs > later.positionUs );
	auto restored = v->Stats();
	CHECK( !restored.audio.error && !restored.error && !restored.finished );
	{
		Locked lock( win );
		win->Command( StopPlay );
	}
	EXPECT( v->Stats().finished );
	// The first entry must advance the playlist while off desktop. The
	// second has a real video tail that must not end with its audio.
	win->Switch( away, false );
	{
		Locked lock( win );
		win->Files( { "/boot/short-v.mp4", "/boot/short-a.mp4" } );
	}
	EXPECT( v->Stats().audio.played && !v->Stats().finished );
	auto start = now();
	EXPECT( v->Stats().audio.timeUs > 1400000 );
	EXPECT( v->Stats().audio.timeUs < 1100000 && v->Stats().audio.played && !v->Stats().finished );
	CHECK( v->WaitForEnd( 8 ) );
	auto tail = v->Stats();
	CHECK( !tail.error && !tail.audio.error && !tail.displayed && tail.audio.finished &&
	       tail.audio.timeUs < 1100000 && now()-start >= 3300000 );
	win->Switch( home, true );
	{
		Locked lock( win );
		win->Files( { "/boot/sample.mp4" } );
	}
	EXPECT( v->Stats().displayed && v->Stats().audio.played );
	CHECK( Desktop().MinimizeAll() >= 1 );
	CHECK( v->WaitForEnd( 8 ) );
	auto done = v->Stats();
	CHECK( !done.error && !done.audio.error && done.audio.finished && done.playbackUs >= 1900000 );
	puts( "fullscreen desktop round trip passed" );
	puts( "background playlist, tail and minimized completion passed" );
	printf( "transitions passed rate=%d peer=%llu shown=%d dropped=%d gaps=%u\n",
	        peer.rate, (unsigned long long)peer.played, restored.displayed, restored.dropped, restored.audio.underruns );
}

int main( int argc, char **argv )
{
	setvbuf( stdout, nullptr, _IOLBF, 0 );
	bool timed = argc >= 2 && !strcmp( argv[1], "--mixed" );
	auto start = now();
	auto app = new Application( "application/x-vnd.syllable-PlayerCheck" );
	app->SetCatalog( "mediaplayer.catalog" );
	std::unique_ptr<AudioOutput> out( timed ? AudioOutput::Shared( "/run/audio-test" ) : nullptr );
	Settings settings;
	auto win = new CheckWindow( Rect( 20,40,659,416 ), settings, out.get() );
	// Match the reference view after subtracting the native menu bar.
	win->ResizeBy( 0, 359-win->screen->GetBounds().Height() );
	app->Unlock();
	win->Show();
	printf( "player window_us=%lld\n", (long long)( now()-start ) );
	usleep( 250000 );
	const char *mode = argv[1+timed];
	if( mode && !strcmp( mode, "--pressure" ) )
	{
		pressure( win );
		_exit( 0 );
	}
	if( mode && !strcmp( mode, "--transitions" ) )
	{
		transitions( win, settings, timed );
		_exit( 0 );
	}
	bool commands = mode && !strcmp( mode, "--commands" );
	if( commands || ( mode && !strcmp( mode, "--resume" ) ) )
	{
		CHECK( !timed );
		{
			Locked lock( win );
			win->Files( { "/boot/h-hd.mp4" } );
		}
		auto view = win->screen;
		EXPECT( view->Stats().audio.played > 10000 );
		auto before = view->Stats();
		EXPECT( view->Stats().audio.recoveries == 1 || view->Stats().finished );
		auto resumed = view->Stats();
		EXPECT( view->Stats().audio.timeUs > resumed.audio.timeUs+500000 &&
		        view->Stats().displayed > resumed.displayed );
		auto s = view->Stats();
		CHECK( resumed.audio.timeUs >= before.audio.timeUs && !s.finished && !s.error && !s.audio.error &&
		       s.audio.device == before.audio.device && s.audio.recoveries == 1 && s.positionUs > before.positionUs );
		printf( "%s passed device=%d time_us=%lld,%lld,%lld\n",
		        commands ? "playing codec recovery" : "playing suspend and resume", s.audio.device, (long long)before.audio.timeUs, (long long)resumed.audio.timeUs, (long long)s.audio.timeUs );
		_exit( 0 );
	}
	// Explicit only, on a disposable guest. Interrupt its activated mixer.
	if( mode && !strcmp( mode, "--recover" ) )
	{
		AudioDevice devices[2];
		int count = AudioOutput::Devices( devices, 2 );
		CHECK( !timed && count > 0 );
		{
			Locked lock( win );
			win->Files( { "/boot/h-hd.mp4" } );
		}
		auto view = win->screen;
		EXPECT( view->Stats().audio.played > 12000 );
		int first = view->Stats().audio.device;
		auto &d = devices[count > 1 && devices[0].id == first ? 1 : 0];
		CHECK( count == 1 || first != d.id );
		{
			Locked lock( win );
			win->Command( PickDevice, d.id );
		}
		EXPECT( view->Stats().audio.device == d.id && view->Stats().audio.played > 24000 );
		auto before = view->Stats().audio;
		auto interruptMixer = [] {
			thread_info task{};
			while( get_next_thread_info( &task ) > 0 )
				if( !strcmp( task.ti_process_name, "audiod" ) )
				{
					CHECK( task.ti_pid > 1 && !kill( task.ti_pid, SIGKILL ) );
					return;
				}
			CHECK( false );
		};
		interruptMixer();
		EXPECT( view->Stats().audio.recoveries == 1 || view->Stats().audio.finished );
		EXPECT( view->Stats().audio.timeUs > before.timeUs + 300000 || view->Stats().audio.finished );
		auto after = view->Stats().audio;
		printf( "recovery previous=%d id=%d rate=%d period=%d retries=%u error=%d\n",
		        first, after.device, after.rate, after.period, after.recoveries, after.error );
		CHECK( after.recoveries == 1 && !after.error && !after.finished && after.device == d.id );
		{
			Locked lock( win );
			view->Pause( true );
		}
		EXPECT( view->Stats().audio.paused );
		interruptMixer();
		usleep( 150000 );
		{
			Locked lock( win );
			CHECK( view->Seek( 4000000 ) );
		}
		EXPECT( view->Stats().audio.timeUs == 4000000 && view->Stats().audio.paused );
		CHECK( view->Stats().audio.recoveries == 1 && view->Stats().audio.device == d.id );
		{
			Locked lock( win );
			view->Pause( false );
		}
		EXPECT( view->Stats().audio.timeUs > 4300000 && !view->Stats().audio.error );
		puts( "recovery passed" );
		_exit( 0 );
	}
	bool soak = mode && !strcmp( mode, "--soak" );
	if( mode && ( soak || !strcmp( mode, "--sustained" ) || !strcmp( mode, "--release" ) ) )
	{
		sustained( win, soak || !strcmp( mode, "--release" ) ? 300 : 30, timed, soak );
		_exit( 0 );
	}
	if( mode && ( !strcmp( mode, "--cycles" ) || !strcmp( mode, "--repeat" ) ) )
	{
		cycles( win, !strcmp( mode, "--cycles" ) ? 100 : 10 );
		_exit( 0 );
	}
	if( mode && !strcmp( mode, "--hd" ) )
	{
		for( auto path : { "/boot/hd.mp4", "/boot/fullhd.mp4", "/boot/g-hd-hevc.mp4", "/boot/g-hd-main10.mp4" } )
			bench( win, path );
		_exit( 0 );
	}
	if( mode && !strcmp( mode, "--switch" ) )
	{
		replacement( win );
		_exit( 0 );
	}
	controls( win );
	for( auto path : { "/boot/sample.mp4", "/boot/hd.mp4", "/boot/fullhd.mp4" } )
		bench( win, path );
	if( access( "/boot/g-hd-vp9.webm", R_OK ) == 0 )
		for( auto path : { "/boot/g-hd-vp9.webm", "/boot/g-hd-hevc.mp4", "/boot/g-hd-main10.mp4" } )
			bench( win, path );
	std::unique_ptr<AudioOutput> second( timed ? AudioOutput::Shared( "/run/audio-test" ) : nullptr );
	auto other = new CheckWindow( Rect( 30,440,669,619 ), settings, second.get() );
	other->Show();
	for( auto w : { win, other } )
	{
		Locked lock( w );
		w->Files( { "/boot/sample.m4a" } );
	}
	for( auto w : { win, other } )
	{
		CHECK( w->screen->WaitForEnd( 8 ) && w->screen->Stats().audio.played == 96000 );
		Locked lock( w );
		w->screen->Close();
	}
	puts( "player passed" );
	_exit( 0 );
}
