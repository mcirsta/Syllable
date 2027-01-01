/* Off-image format and seek checks. Run with the installed DSO and the
 * fixed-address reference on the same synthetic input files. */
#include <media/audio.h>
#include <media/playback.h>
#include <algorithm>
#include <syllable/sysinfo.h>
#include <unistd.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace os;
using namespace std::chrono;

static int failures;
static const char *path;
static int secondsInClip, seekUs;
#define CHECK(test) do { if( !(test) ) { printf( "format failure %s line %d: %s\n", path, __LINE__, #test ); ++failures; return; } } while( 0 )

static int64_t now()
{
	return duration_cast<microseconds>( steady_clock::now().time_since_epoch() ).count();
}

struct Capture : AudioOutput
{
	int peak = 0;
	uint64_t frames = 0;
	int quiet = 0, longest = 0;
	uint32_t hash = 0;
	bool equal = true;
	int Open( int ) override { return 48000; }
	int Write( const int16_t *pcm, int n ) override
	{
		for( int i = 0; i < n; ++i )
		{
			quiet = pcm[2*i] || pcm[2*i+1] ? 0 : quiet+1;
			longest = std::max( quiet, longest );
			peak = std::max( peak, std::abs( int( pcm[2*i] ) ) );
			equal &= pcm[2*i] == pcm[2*i+1];
			hash = hash * 33 + uint16_t( pcm[2*i] );
		}
		frames += n;
		return 0;
	}
	int Flush() override { frames = peak = hash = 0; return 0; }
	int Drain() override { return 0; }
	void Close() override {}
	int Pause( bool ) override { return 0; }
	int Position( AudioPosition &pos ) override
	{
		pos = { frames, now(), 0, 0, false };
		return 0;
	}
};

static void audio( bool movie )
{
	Capture sink;
	AudioSession session;
	int rc = session.Open( path, &sink );
	if( rc ) printf( "open rc=%d\n", rc );
	CHECK( !rc && session.WaitForEnd( 15 ) );
	auto frames = sink.frames;
	auto hash = sink.hash;
	printf( "audio %s samples=%llu peak=%d hash=%08x error=%d\n", path,
	        (unsigned long long)frames, sink.peak, hash, session.Stats().error );
	CHECK( !session.Stats().error && sink.peak > 1000 && sink.peak < 9000 );
	if( !movie )
		CHECK( frames == 96000 );
	else
		CHECK( frames >= secondsInClip*48000u-1000 && frames <= secondsInClip*48000u+7000 );
	if( strstr( path, "mono" ) )
		CHECK( sink.equal );
	rc = session.Seek( seekUs );
	if( rc ) printf( "seek rc=%d\n", rc );
	CHECK( !rc && session.WaitForEnd( 15 ) );
	printf( "seek %s samples=%llu peak=%d error=%d\n", path,
	        (unsigned long long)sink.frames, sink.peak, session.Stats().error );
	// Matroska timestamps resolve to one millisecond. PCM, MP3,
	// FLAC, Ogg and MP4 fixtures have sample-resolution timestamps.
	int tolerance = strstr( path, ".webm" ) ? 48 : 1;
	CHECK( !session.Stats().error && sink.peak > 1000 );
	CHECK( std::abs( int64_t( sink.frames )+seekUs*48LL/1000-int64_t( frames ) ) <= tolerance );
}

static void video()
{
	Playback decoder;
	PlaybackFrame frame;
	VideoConverter converter;
	uint8_t rgb[160*90*4];
	auto start = now();
	CHECK( decoder.Open( path, 2, Playback::VideoOnly ) == 0 );
	int64_t last = -1;
	int rc, count = 0;
	uint32_t digest = 0;
	while( ( rc = decoder.Next( frame ) ) == 1 )
	{
		auto picture = frame.Picture();
		CHECK( picture.width == 320 && picture.height == 180 );
		CHECK( picture.depth == ( strstr( path, "main10" ) ? 10 : 8 ) );
		CHECK( frame.TimeUs() >= last );
		last = frame.TimeUs();
		CHECK( converter.Convert( picture, rgb, sizeof rgb, 160*4, 160, 90 ) == 0 );
		for( auto byte : rgb )
			digest = digest*33 + byte;
		++count;
	}
	printf( "format %s frames=%d hash=%08x ms=%.2f last=%lld rc=%d\n",
	        path, count, digest, ( now()-start )/1000., (long long)last, rc );
	CHECK( rc == 0 && count == secondsInClip*25 && digest && last >= secondsInClip*1000000-100000 );
	CHECK( decoder.Seek( seekUs ) == 0 && decoder.Next( frame ) == 1 );
	printf( "video seek %s pts=%lld\n", path, (long long)frame.TimeUs() );
	CHECK( frame.TimeUs() >= seekUs && frame.TimeUs() < seekUs+100000 );
}

static void queues( int depth )
{
	system_info before, sample;
	get_system_info( &before );
	Playback decoder;
	PlaybackFrame frame;
	auto start = now();
	CHECK( !decoder.Open( path, 2, Playback::VideoOnly, -1, -1, depth ) );
	int peak = 0, progress = 0, rc, n = 0;
	int64_t held = 0;
	while( ( rc = decoder.Next( frame ) ) == 1 )
	{
		if( ++n == 30 )
		{
			auto pause = now();
			usleep( 600000 ); // let the producer fill at a fixed frame
			held = now()-pause;
			progress = decoder.Queued().queued;
		}
		get_system_info( &sample );
		peak = std::max( peak, 4*( before.nFreePages-sample.nFreePages ) );
	}
	auto elapsed = now()-start-held;
	auto q = decoder.Queued();
	frame.Release();
	decoder.Close();
	get_system_info( &sample );
	printf( "queue %s depth=%d at30=%d peak=%d frames=%d ms=%.1f peak_KiB=%d retained_KiB=%d\n",
	        path, q.capacity, progress, q.peak, n, elapsed/1e3, peak, 4*(before.nFreePages-sample.nFreePages) );
	CHECK( !rc && n == ( strstr( path, "fullhd" ) ? 60 : 120 ) && q.peak <= depth && q.capacity == depth );
}

static void profile()
{
	Playback decoder;
	PlaybackFrame frame;
	auto start = now();
	CHECK( !decoder.Open( path, 2, Playback::VideoOnly ) );
	int rc, n = 0;
	uint32_t digest = 0;
	while( ( rc = decoder.Next( frame ) ) == 1 )
	{
		++n;
		CHECK( frame.Width() == 640 && frame.Height() == 360 );
		for( int y = 0; y < 360; y += 17 )
			digest = digest*33 + frame.Plane( 0 )[y*frame.Stride( 0 )+n];
	}
	printf( "profile %s n=%d digest=%08x ms=%.2f\n", path, n, digest, ( now()-start )/1e3 );
	CHECK( !rc && n == 250 && digest );
}

static void large()
{
	Playback decoder;
	PlaybackFrame frame;
	path = "/run/cd/large.mp4";
	CHECK( !decoder.Open( path, 0, Playback::VideoOnly ) );
	CHECK( !decoder.Seek( 1000000 ) && decoder.Next( frame ) == 1 && frame.TimeUs() == 1000000 );
	puts( "large file passed" );
}

static void extra()
{
	std::atomic<bool> cancel{ true };
	Playback decoder;
	PlaybackFrame frame;
	for( auto name : { "test.mov", "test.m4v", "test.mka", "test.mp2", "test.oga",
	                   "test.mpeg", "test.mts", "test.m2ts", "cover.mp3", "switch.mkv",
	                   "gap.ts", "restart.ts", "noise.mp4", "cut.mp4" } )
	{
		char file[96];
		snprintf( file, sizeof file, "/boot/h-%s", name );
		path = file;
		bool cut = strstr( name, "cut" );
		int rc = decoder.Open( path );
		printf( "extra %s open=%d\n", path, rc );
		CHECK( !rc );
		auto &info = decoder.Info();
		if( strstr( name, "cover" ) )
			CHECK( info.video < 0 && info.audio == 0 && info.tracks.size() == 2 && !info.tracks[1].supported );
		if( strstr( name, "switch" ) )
		{
			CHECK( info.video == 0 && info.audio == 3 && !info.tracks[2].supported );
			CHECK( info.title.size() == 511 && info.artist == "Tést artist" );
		}
		int64_t last = -1, gap = 0;
		int n = 0;
		while( ( rc = decoder.Next( frame ) ) == 1 )
		{
			if( !frame.Samples() )
			{
				CHECK( frame.TimeUs() >= last );
				gap = std::max( gap, frame.TimeUs()-last );
				last = frame.TimeUs();
			}
			++n;
		}
		printf( "extra %s count=%d gap=%lld bad=%d rc=%d\n", path, n, (long long)gap, decoder.Queued().damaged, rc );
		CHECK( n > 0 && ( cut ? rc < 0 : rc == 0 ) );
		if( strstr( name, "gap" ) )
		{
			CHECK( gap >= 1000000 && gap < 1100000 );
			Capture sink;
			AudioSession session;
			CHECK( !session.Open( path, &sink ) && session.WaitForEnd( 15 ) );
			CHECK( !session.Stats().error && sink.longest > 45000 && sink.longest < 50000 );
		}
		if( strstr( name, "restart" ) )
			CHECK( last > 11800000 && last < 12100000 && gap < 100000 );
		if( strstr( name, "noise" ) )
			CHECK( n >= 20 && decoder.Queued().damaged > 0 );
	}
	path = "/boot/h-switch.mkv";
	CHECK( !decoder.Open( path, 0, Playback::Presentation, 1 ) );
	CHECK( decoder.Info().video == 1 && decoder.Info().audio == 3 && decoder.HasAudio() );
	CHECK( decoder.Open( path, 0, Playback::AudioOnly, -1, 2 ) == -ENOTSUP );
	CHECK( decoder.Open( path, 0, Playback::VideoOnly, 3 ) == -EINVAL );
	CHECK( decoder.Open( path, 0, Playback::Both, -1, -1, 0, &cancel ) == -ECANCELED );
	cancel = false;
	CHECK( !decoder.Open( path, 0, Playback::Both, -1, -1, 0, &cancel ) );
	cancel = true;
	CHECK( decoder.Next( frame ) == -ECANCELED );
	decoder.Close();
	CHECK( decoder.Open( "/dev/null" ) < 0 );
	path = "/boot/h-long.mp4";
	CHECK( !decoder.Open( path, 0, Playback::VideoOnly ) );
	for( int64_t at : { 298000000, 8500000, 170000000, 0 } )
	{
		CHECK( !decoder.Seek( at ) && decoder.Next( frame ) == 1 );
		CHECK( frame.TimeUs() >= at && frame.TimeUs() < at+50000 );
	}
	puts( "extra checks passed" );
}

int main( int argc, char **argv )
{
	setvbuf( stdout, nullptr, _IOLBF, 0 );
	if( argc == 2 && !strcmp( argv[1], "--large" ) )
	{
		large();
		return failures != 0;
	}
	if( argc == 2 && !strcmp( argv[1], "--extra" ) )
	{
		extra();
		return failures != 0;
	}
	if( argc == 2 && !strcmp( argv[1], "--queues" ) )
	{
		for( auto name : { "/boot/hd.mp4", "/boot/fullhd.mp4" } )
		{
			path = name;
			for( int depth : { 6, 2, 3, 4, 6 } )
				queues( depth );
		}
		return failures != 0;
	}
	if( argc == 2 && !strcmp( argv[1], "--profile" ) )
	{
		for( auto name : { "/boot/h-mpeg2.mpg", "/boot/h-vp8.webm", "/boot/h-vp9.webm", "/boot/h-main10.mp4" } )
		{
			path = name;
			profile();
		}
		return failures != 0;
	}
	for( auto name : { "s16.wav", "s24.wav", "s32.wav", "float.wav", "u8.wav", "mono.wav",
	                   "test.mp3", "test.flac", "test.ogg", "test.opus",
	                   "mpeg1.mpg", "mpeg2.ts", "part2.avi", "vp8.webm", "vp9.webm", "hevc.mp4", "main10.mp4" } )
	{
		char file[96];
		snprintf( file, sizeof file, "/boot/g-%s", name );
		path = file;
		secondsInClip = strstr( file, "g-mpeg" ) ? 6 : 2;
		seekUs = secondsInClip == 6 ? 3760000 : 750000;
		bool movie = !strstr( file, ".wav" ) && !strstr( file, "g-test." );
		if( movie )
			video();
		audio( movie );
	}
	printf( "formats failures=%d\n", failures );
	return failures != 0;
}
