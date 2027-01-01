/* Off-image format and seek checks. Run with the installed DSO and the
 * fixed-address reference on the same synthetic input files. */
#include <media/audio.h>
#include <media/playback.h>
#include <algorithm>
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
	uint32_t hash = 0;
	bool equal = true;
	int Open( int ) override { return 48000; }
	int Write( const int16_t *pcm, int n ) override
	{
		for( int i = 0; i < n; ++i )
		{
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

int main()
{
	setvbuf( stdout, nullptr, _IOLBF, 0 );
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
