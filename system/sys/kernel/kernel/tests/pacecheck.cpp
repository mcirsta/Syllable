/* Manual, off-image only. Use the same VideoView sources with timing probes. */
#ifdef PLAYBACK_TRACE
#include "playback_trace.h"
#include <semaphore.h>
#include <poll.h>
#endif
#include <media/videoview.h>
#include <gui/desktop.h>
#include <gui/window.h>
#include <util/application.h>
#include <syllable/sysinfo.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <atomic>
#include <unistd.h>

using namespace os;
using namespace std::chrono;
#define CHECK(x) do { if( !( x ) ) { printf( "pace failure %d: %s\n", __LINE__, #x ); _exit( 1 ); } } while( 0 )
static int64_t now() { return duration_cast<microseconds>( steady_clock::now().time_since_epoch() ).count(); }

#ifdef PLAYBACK_TRACE
// Link-wrap the probe's calls to read, including the FFmpeg file protocol.
extern "C" ssize_t __real_read( int, void *, size_t );
extern "C" ssize_t __wrap_read( int fd, void *data, size_t size )
{
	if( !trace::reads )
		return __real_read( fd, data, size );
	auto start = now();
	ssize_t n = __real_read( fd, data, size );
	int saved = errno;
	trace::reads->add( now()-start );
	errno = saved;
	return n;
}
#endif

// One outstanding picture. Inspect only after acquiring the window lock at EOF.
struct Sample { int64_t convert, dispatch, draw, sync, interval, age; };
static Sample samples[2048];
static int count, width, height;
static int64_t previous;
#ifdef PLAYBACK_TRACE
static int reportFD = -1;
static void waitForReport()
{
	if( reportFD >= 0 )
	{
		pollfd fd{ reportFD, POLLIN, 0 };
		char ack;
		CHECK( poll( &fd, 1, 5000 ) == 1 && read( reportFD, &ack, 1 ) == 1 && ack == '!' );
	}
}

static int starts;
static sem_t presented;
static int64_t firstPaint;

static void startup( int fps )
{
	const auto &s = trace::stats;
	CHECK( count && s.worker >= s.start && s.opened >= s.worker && s.session >= s.opened &&
	       s.decoded >= s.session && s.allocating >= s.decoded && s.raster >= s.allocating &&
	       s.converted >= s.raster && firstPaint >= s.converted );
	printf( "startup fps=%d worker_us=%lld video_us=%lld audio_us=%lld decode_us=%lld "
	        "prepare_us=%lld bitmap_us=%lld convert_us=%lld post_us=%lld dispatch_us=%lld "
	        "draw_us=%lld sync_us=%lld total_us=%lld\n", fps,
	        (long long)( s.worker-s.start ), (long long)( s.opened-s.worker ),
	        (long long)( s.session-s.opened ), (long long)( s.decoded-s.session ),
	        (long long)( s.allocating-s.decoded ), (long long)( s.raster-s.allocating ),
	        (long long)( s.converted-s.raster ),
	        (long long)( firstPaint-s.converted-samples[0].dispatch-samples[0].draw ),
	        (long long)samples[0].dispatch, (long long)( samples[0].draw-samples[0].sync ),
	        (long long)samples[0].sync, (long long)( firstPaint-s.start ) );
}
#endif

void recordPresentation( int w, int h, int64_t convert, int64_t dispatch, int64_t draw,
                         int64_t sync, int64_t completed, int64_t age )
{
	CHECK( count < 2048 );
	width = w;
	height = h;
	samples[count++] = { convert, dispatch, draw, sync, previous ? completed-previous : 0, age };
	previous = completed;
#ifdef PLAYBACK_TRACE
	if( count == 1 )
	{
		firstPaint = completed;
		if( starts ) CHECK( !sem_post( &presented ) );
	}
#endif
}

static void report( const char *name, int64_t Sample::*field, int first = 0 )
{
	int64_t values[2048];
	int n = 0;
	for( int i = first; i < count; ++i )
		values[n++] = samples[i].*field;
	if( !n )
		return;
	std::sort( values, values+n );
	printf( " %s=%.2f/%.2f/%.2f", name, values[(n-1)/2]/1e3, values[(95*n-1)/100]/1e3,
	        values[(99*n-1)/100]/1e3 );
}

// Assign the interval crossing one second to startup. A warm interval
// must begin at least one second after the first completed presentation.
static void phases( int fps )
{
	int first = 1, slow = 0, early = 0;
	int64_t elapsed = 0, peak = 0;
	for( int i = 1; i < count; ++i )
	{
		auto gap = samples[i].interval;
		bool late = gap*fps > 1500000;
		if( elapsed < 1000000 )
		{
			first = i+1;
			early += late;
			peak = std::max( peak, gap );
		}
		else
			slow += late;
		elapsed += gap;
	}
	printf( "phases startup=%d startup_slow=%d startup_max_ms=%.2f steady=%d steady_slow=%d",
	        first-1, early, peak/1e3, count-first, slow );
	report( "steady_ms", &Sample::interval, first );
	puts( "" );
}

// Prefer an exact mode, then the smallest one fitting the picture.
// If none fits, report the actual downscaled output of the largest mode.
static IPoint selectMode( int w, int h )
{
	auto app = Application::GetInstance();
	auto original = Desktop().GetScreenMode();
	int best = -1;
	screen_mode chosen = original;
	int modes = app->GetScreenModeCount();
	for( int i = 0; i < modes; ++i )
	{
		screen_mode m;
		if( app->GetScreenModeInfo( i, &m ) || m.m_eColorSpace != original.m_eColorSpace )
			continue;
		int area = m.m_nWidth * m.m_nHeight;
		int score = m.m_nWidth >= w && m.m_nHeight >= h ? 100000000-area : area;
		if( score > best )
		{
			best = score;
			chosen = m;
		}
	}
	if( best >= 0 && ( chosen.m_nWidth != original.m_nWidth || chosen.m_nHeight != original.m_nHeight ) )
		Desktop().SetScreenMode( &chosen, false );
	return Desktop().GetResolution();
}

static void measure( VideoView *v, const VideoOptions &options, int w, int h, int fps, bool full )
{
	Window *win = v->GetWindow();
	auto size = full ? selectMode( w, h ) : IPoint( 640,360 );
	char path[80];
	snprintf( path, sizeof path, "/boot/j-%dx%d-%d.mp4", w, h, fps );
	CHECK( !win->Lock() );
	win->SetFrame( Rect( 0,0,size.x-1,size.y-1 ) );
	v->SetFrame( win->GetBounds() );
	win->Sync();
	win->Unlock();
	usleep( 150000 );
	CHECK( !win->Lock() );
	CHECK( v->GetBounds().Width()+1 == size.x && v->GetBounds().Height()+1 == size.y );
	count = previous = 0;
	system_info before, after;
	get_system_info( &before );
	auto start = now();
#ifdef PLAYBACK_TRACE
	trace::stats = {};
	trace::resumed = false;
	trace::drained = 0;
	trace::stats.start = start;
#endif
	CHECK( !v->Open( path, options ) );
	win->Unlock();
#ifdef PLAYBACK_TRACE
	// Separate repeated first frames from full-clip pacing. The window
	// lock ensures the painting thread has published its final stats.
	if( starts )
	{
		timespec limit;
		clock_gettime( CLOCK_REALTIME, &limit );
		limit.tv_sec += 8;
		while( sem_timedwait( &presented, &limit ) )
			CHECK( errno == EINTR );
		CHECK( !win->Lock() );
		auto s = v->Stats();
		CHECK( s.displayed && !s.error && !s.audio.error && trace::resumed.load() );
		v->Close();
		win->Unlock();
		waitForReport();
		startup( fps );
		return;
	}
#endif
	int peak = 0;
	while( !v->WaitForEnd( 1 ) )
	{
		get_system_info( &after );
		peak = std::max( peak, 4*( before.nFreePages-after.nFreePages ) );
		CHECK( now()-start < 180000000 );
	}
	auto elapsed = now()-start;
	get_system_info( &after );
	CHECK( !win->Lock() );
	auto s = v->Stats();
	auto length = v->Info().durationUs;
	v->Close();
	win->Unlock();
#ifdef PLAYBACK_TRACE
	waitForReport();
#endif
	int64_t active = 0;
	for( int i = 0; i < before.nCPUCount; ++i )
		active += after.asCPUInfo[i].nActiveTime-before.asCPUInfo[i].nActiveTime;
	int slow = 0;
	for( int i = 1; i < count; ++i )
		slow += samples[i].interval*fps > 1500000;
	printf( "pace %dx%dp%d %s view=%dx%d picture=%dx%d native=%d shown=%d/%lld dropped=%d slow=%d "
	        "cpu=%.2f peak_KiB=%d first_ms=%.1f elapsed_ms=%.1f hz=%d played=%llu gaps=%u error=%d,%d",
	        w,h,fps,full ? "full" : "window",size.x,size.y,width,height,width==w && height==h,
	        s.displayed,(long long)( length*fps+500000 )/1000000,s.dropped,slow,
	        100.*active/(elapsed*before.nCPUCount),peak,s.firstUs/1e3,elapsed/1e3,s.audio.rate,
	        (unsigned long long)s.audio.played,s.audio.underruns,s.error,s.audio.error );
	printf( " device=%u starve=%u empty=%u", s.audio.events.deviceUnderruns,
	        s.audio.events.starvations, s.audio.events.emptyStops );
	report( "convert", &Sample::convert );
	report( "dispatch", &Sample::dispatch );
	report( "draw", &Sample::draw );
	report( "sync", &Sample::sync );
	report( "interval", &Sample::interval, 1 );
	report( "age", &Sample::age );
	puts( "" );
	phases( fps );
#ifdef PLAYBACK_TRACE
	trace::stats.completed = start+elapsed;
	startup( fps );
	trace::stats.report();
	if( getenv( "PACE_USER" ) )
		CHECK( getuid() == 1000 && geteuid() == 1000 && trace::stats.audioNice == 0 && trace::stats.feederNice == 0 );
	CHECK( trace::drained.load() && !!trace::stats.stall == !!getenv( "PACE_STALL" ) );
	CHECK( trace::stats.latePaint.count+trace::stats.lateDecode.count == s.dropped );
	CHECK( trace::stats.conversion.count == s.converted && trace::stats.video.frames >= count );
	CHECK( trace::stats.audio.read.count && trace::stats.video.read.count );
	CHECK( trace::stats.buffers[0].wall.count + trace::stats.buffers[1].wall.count > 0 );
	CHECK( trace::stats.codecNice == trace::stats.workerNice );
	CHECK( ( trace::stats.primed >= 0 ) == !!getenv( "PACE_PRIME" ) );
	CHECK( trace::stats.conversion.count < 2 || trace::stats.second >= 0 );
#endif
	CHECK( count && count == s.displayed && !s.error && !s.audio.error && !s.audio.queued );
	CHECK( s.audio.rate > 0 && ( length == 10000000 || length == 30000000 ) );
	CHECK( s.audio.played == uint64_t( length/1000000 )*s.audio.rate );
}

#ifndef PLAYBACK_TRACE
// Force the same 48 -> 44.1 kHz conversion even on a VM without HDA.
// Give each worker a separate session, decoder, output and clock.
class MemoryOutput final : public AudioOutput
{
	uint64_t played = 0;
public:
	int writes = 0, shortWrites = 0, period = 512;
	int Period() const override { return period; }
	int Open( int ) override { played = writes = shortWrites = 0; return 44100; }
	int Write( const int16_t *, int n ) override
	{
		CHECK( n > 0 && n <= 512 && !shortWrites );
		++writes;
		shortWrites += n%period != 0;
		played += n;
		return 0;
	}
	int Position( AudioPosition &pos ) override { pos = { played, now(), 0, 0, false }; return 0; }
	int Pause( bool ) override { return 0; }
	int Flush() override { played = 0; return 0; }
	int Drain() override { return 0; }
	void Close() override {}
};

// A complete sample table permits a forward jump. Compare its first
// picture with a normal seek, then check that a rewind clears the policy.
static void recovery()
{
	Playback video;
	PlaybackFrame frame, reference;
	CHECK( !video.Open( "/boot/j-1280x720-60.mp4", 2, Playback::VideoOnly ) );
	CHECK( video.VideoEndUs() >= 10000000 && video.Next( frame ) == 1 );
	video.CatchUp( true, 4200000 );
	int n = 0;
	do
	{
		CHECK( ++n < 24 && video.Next( frame ) == 1 );
	} while( frame.TimeUs() < 3500000 );
	CHECK( frame.TimeUs() == 4000000 );
	CHECK( !video.Seek( 4000000 ) && video.Next( reference ) == 1 && reference.TimeUs() == frame.TimeUs() );
	for( int i = 0; i < 3; ++i )
		for( int y = 0; y < ( i ? 360 : 720 ); ++y )
			CHECK( !memcmp( frame.Plane( i )+y*frame.Stride( i ),
			                reference.Plane( i )+y*reference.Stride( i ), i ? 640 : 1280 ) );
	CHECK( !video.Seek( 0 ) );
	for( int i = 0; i < 12; ++i )
		CHECK( video.Next( frame ) == 1 && frame.TimeUs() == ( i*1000000+30 )/60 );
	// Matroska cues do not prove a complete sample table.
	CHECK( !video.Open( "/boot/sample.mkv", 1, Playback::VideoOnly ) && video.VideoEndUs() < 0 );
	video.CatchUp( true, 1800000 );
	while( ( n = video.Next( frame ) ) == 1 )
		CHECK( frame.TimeUs() >= 0 );
	CHECK( !n && !video.Seek( 0 ) && video.Next( frame ) == 1 );
	puts( "indexed recovery, pixels, rewind and fallback passed" );
}

static void stress( int rounds )
{
	std::atomic<int> done{};
	auto run = [&] {
		AudioSession audio;
		MemoryOutput out;
		for( int i = 0; i < rounds; ++i )
		{
			out.period = 512 >> ( i%3 );
			CHECK( !audio.Open( "/boot/sample.m4a", &out ) && audio.WaitForEnd( 15 ) );
			auto s = audio.Stats();
			CHECK( s.played == 88200 && !s.error && !s.queued );
			CHECK( out.shortWrites == 1 && ( i%3 || out.writes == 173 ) );
			audio.Close();
		}
		++done;
	};
	std::thread first( run ), second( run );
	int clips = 0;
	do
	{
		Playback video;
		PlaybackFrame frame;
		CHECK( !video.Open( "/boot/sample.mp4", 1, Playback::VideoOnly ) );
		for( int i = 0; i < 48; ++i )
			CHECK( video.Next( frame ) == 1 );
		CHECK( !video.Next( frame ) );
		++clips;
	} while( done < 2 );
	first.join();
	second.join();
	printf( "resampling passed sessions=%d clips=%d\n", rounds*2, clips );
}
#endif

int main( int argc, char **argv )
{
	setvbuf( stdout, nullptr, _IOLBF, 0 );
#ifndef PLAYBACK_TRACE
	if( argc == 2 && ( !strcmp( argv[1], "--stress" ) || !strcmp( argv[1], "--release" ) ) )
	{
		recovery();
		stress( !strcmp( argv[1], "--release" ) ? 128 : 8 );
		return 0;
	}
#endif
	auto app = new Application( "application/x-vnd.syllable-pacecheck" );
	auto original = Desktop().GetScreenMode();
	auto win = new Window( Rect( 0,0,639,359 ), "pace", "Pacing", WND_NO_BORDER );
	auto v = new VideoView( win->GetBounds() );
	win->AddChild( v );
	win->SetSizeLimits( Point( 79,47 ), Point( 4095,4095 ) );
	app->Unlock();
	win->Show();
	std::unique_ptr<AudioOutput> timed;
#ifdef PLAYBACK_TRACE
	if( argc == 3 && !strcmp( argv[1], "--mixed" ) )
		reportFD = atoi( argv[2] );
#endif
	if( argc >= 2 && !strcmp( argv[1], "--mixed" ) )
		timed.reset( AudioOutput::Shared( "/run/audio-test" ) );
	VideoOptions options;
	options.output = timed.get();
#ifdef PLAYBACK_TRACE
	if( const char *repeats = getenv( "PACE_STARTS" ) )
	{
		starts = atoi( repeats );
		CHECK( starts > 0 && starts <= 64 && !sem_init( &presented, 0, 0 ) );
		for( int i = 0; i < starts; ++i )
			measure( v, options, 1920,1080,60,true );
		CHECK( !sem_destroy( &presented ) );
		puts( "startup passed" );
		_exit( 0 );
	}
	if( !getenv( "PACE_HD" ) )
#endif
	{
		measure( v, options, 1280,720,60,false );
		measure( v, options, 1280,720,60,true );
	}
	measure( v, options, 1920,1080,30,true );
	measure( v, options, 1920,1080,60,true );
	auto size = Desktop().GetResolution();
	if( size.x != original.m_nWidth || size.y != original.m_nHeight )
		CHECK( Desktop().SetScreenMode( &original, false ) );
	puts( "pacing passed" );
	_exit( 0 );
}
