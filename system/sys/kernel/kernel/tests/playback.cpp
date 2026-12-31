/* Manual playback checks. The host generates the streams with playback-samples.sh. */
#include <media/playback.h>
#include <syllable/sysinfo.h>
#ifdef PLAYBACK_NATIVE
extern "C" {
#include <libavutil/cpu.h>
}
#endif
#include <link.h>
#include <sys/wait.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <time.h>
#include <unistd.h>

using namespace os;

static void check( bool ok, const char *why, int status = 0 )
{
	if( !ok )
	{
		printf( "playback error %s (%d)\n", why, status );
		exit( 1 );
	}
}

static int64_t now()
{
	timespec t;
	clock_gettime( CLOCK_MONOTONIC, &t );
	return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static uint32_t pixels( const PlaybackFrame &f, uint32_t hash )
{
	for( int i = 0; i < 3; ++i )
	{
		int w = f.Width() >> ( i > 0 ), h = f.Height() >> ( i > 0 );
		check( f.Plane( i ) && f.Stride( i ) >= w, "video plane" );
		for( int y = 0; y < h; ++y )
		{
			const uint8_t *row = f.Plane( i ) + y * f.Stride( i );
			for( int x = 0; x < w; ++x )
				hash = ( hash ^ row[x] ) * 16777619u;
		}
	}
	return hash;
}

static uint32_t verify( const char *name, bool video, bool audio )
{
	Playback decoder;
	PlaybackFrame frame, held;
	int status = decoder.Open( name );
	check( status == 0, name, status );
	int frames = 0, samples = 0;
	int64_t lastVideo = -1, lastAudio = -1;
	uint32_t hash = 2166136261u, first = 0;
	double power = 0;
	while( ( status = decoder.Next( frames ? frame : held ) ) > 0 )
	{
		auto &f = frames ? frame : held;
		check( f.DurationUs() > 0, "frame duration" );
		if( f.GetFormat() == PlaybackFrame::YUV420P )
		{
			check( f.Width() == 160 && f.Height() == 96 && f.TimeUs() > lastVideo, "video order" );
			lastVideo = f.TimeUs();
			hash = pixels( f, hash );
			if( !frames )
				first = hash;
			++frames;
		}
		else
		{
			check( f.GetFormat() == PlaybackFrame::FloatPlanar && f.Channels() == 2 &&
			       f.SampleRate() == 48000 && f.TimeUs() > lastAudio, "audio order" );
			lastAudio = f.TimeUs();
			samples += f.Samples();
			for( int ch = 0; ch < 2; ++ch )
			{
				auto plane = reinterpret_cast<const float *>( f.Plane( ch ) );
				for( int i = 0; i < f.Samples(); ++i )
					power += plane[i] * plane[i];
			}
		}
	}
	printf( "decoded %s frames=%d samples=%d hash=%08x status=%d\n", name, frames, samples, hash, status );
	check( !status && !decoder.Next( frame ), "EOF", status );
	check( frames == ( video ? 48 : 0 ), "drain" );
	check( audio ? ( samples == 96000 && power > 1 && std::isfinite( power ) ) : samples == 0, "audio samples", samples );
	check( decoder.DurationUs() >= 1950000 && decoder.DurationUs() < 2100000, "duration" );
	check( decoder.Seek( -1 ) < 0 && decoder.Seek( 9000000 ) < 0, "range" );
	check( decoder.Seek( 1250000 ) == 0, "seek" );
	bool wantVideo = video, wantAudio = audio;
	while( wantAudio || wantVideo )
	{
		check( decoder.Next( frame ) == 1 && frame.TimeUs() >= 1250000, "preroll" );
		if( wantVideo && frame.GetFormat() == PlaybackFrame::YUV420P )
		{
			check( frame.TimeUs() < 1320000, "seek video", frame.TimeUs() );
			wantVideo = false;
		}
		if( wantAudio && frame.GetFormat() == PlaybackFrame::FloatPlanar )
		{
			check( frame.TimeUs() == 1250000 && frame.Samples() > 0, "seek audio", frame.TimeUs() );
			wantAudio = false;
		}
	}
	check( decoder.Seek( 0 ) == 0 && decoder.Next( frame ) == 1 && frame.TimeUs() < 50000, "rewind" );
	usleep( 50000 ); // let the producer fill the queue before cancellation
	decoder.Close();
	check( decoder.Next( frame ) < 0, "closed" );
	if( video )
		check( pixels( held, 2166136261u ) == first, "held frame changed" );
	held.Release();
	check( held.GetFormat() == PlaybackFrame::Empty && !held.Plane( 0 ), "release" );
	return hash;
}

static void measure( const char *name, int threads, int expected )
{
	Playback decoder;
	PlaybackFrame frame;
	system_info before, after;
	check( get_system_info( &before ) == 0, "before" );
	int64_t start = now(), first = 0;
	int status = decoder.Open( name, threads );
	check( !status, name, status );
	int frames = 0, samples = 0;
	while( ( status = decoder.Next( frame ) ) == 1 )
	{
		if( frame.GetFormat() == PlaybackFrame::YUV420P )
		{
			if( !frames++ )
				first = now() - start;
		}
		else
			samples += frame.Samples();
	}
	int64_t elapsed = now() - start;
	check( !status && frames == expected && samples == 96000 && elapsed > 0, "benchmark drain", status );
	check( get_system_info( &after ) == 0, "after" );
	int64_t active = 0;
	for( int i = 0; i < after.nCPUCount; ++i )
		active += after.asCPUInfo[i].nActiveTime - before.asCPUInfo[i].nActiveTime;
	printf( "decode %s threads=%d frames=%d first_ms=%.2f total_ms=%.2f fps=%.2f cpu=%.1f delta_KiB=%d\n",
		name, threads, frames, first / 1000.0, elapsed / 1000.0, frames * 1000000.0 / elapsed,
		100.0 * active / ( elapsed * after.nCPUCount ), ( before.nFreePages - after.nFreePages ) * 4 );
}

#ifndef PLAYBACK_NATIVE
/* Count code pages only. Touch one byte per page to separate the cost
 * of mapping text from the private packet and frame allocations. */
static int touchCode( dl_phdr_info *image, size_t, void *data )
{
	if( !strstr( image->dlpi_name, "libplayback.so.1" ) )
		return 0;
	for( int i = 0; i < image->dlpi_phnum; ++i )
	{
		const auto &p = image->dlpi_phdr[i];
		if( p.p_type != PT_LOAD || !( p.p_flags & PF_X ) )
			continue;
		check( !( p.p_flags & PF_W ), "writable text" );
		const uintptr_t start = image->dlpi_addr + p.p_vaddr;
		for( uintptr_t pos = start; pos < start + p.p_filesz; pos = ( pos | 4095u ) + 1 )
		{
			(void)*reinterpret_cast<const volatile uint8_t *>( pos );
			++*static_cast<int *>( data );
		}
	}
	return 1;
}

static void pair( bool first )
{
	system_info before, after;
	int pages = 0;
	check( get_system_info( &before ) == 0, "free pages" );
	check( dl_iterate_phdr( touchCode, &pages ) && pages, "shared library" );
	check( get_system_info( &after ) == 0, "free pages" );
	printf( "client=%d text_pages=%d free_page_delta=%d\n", first ? 1 : 2,
	        pages, before.nFreePages - after.nFreePages );

	// Fork before starting the producer. Exec gives the second client
	// independent mappings instead of inheriting the first client's text.
	int gate[2], pid = 0;
	if( first )
	{
		check( pipe( gate ) == 0 && ( pid = fork() ) >= 0, "client fork" );
		if( !pid )
		{
			close( gate[1] );
			char c;
			if( read( gate[0], &c, 1 ) == 1 )
			{
				close( gate[0] );
				execl( "/boot/playcheck", "playcheck", "second", (char *)nullptr );
			}
			_exit( 1 );
		}
		close( gate[0] );
	}
	Playback decoder;
	PlaybackFrame frame;
	check( decoder.Open( "/boot/sample.mp4" ) == 0 && decoder.Next( frame ) == 1, "client open" );
	if( first )
	{
		check( write( gate[1], "x", 1 ) == 1, "start second client" );
		close( gate[1] );
	}
	int video = 0, samples = 0, status;
	do
	{
		video += frame.GetFormat() == PlaybackFrame::YUV420P;
		samples += frame.Samples();
	} while( ( status = decoder.Next( frame ) ) == 1 );
	check( !status && video == 48 && samples == 96000, "client drain" );
	if( first )
		check( waitpid( pid, &status, 0 ) == pid && !status, "second client" );
}
#endif

// Separate pass so hashing every pixel never enters the timed loop.
static void digest( const char *path )
{
	Playback decoder;
	PlaybackFrame f;
	check( decoder.Open( path ) == 0, path );
	uint32_t video = 2166136261u, audio = video;
	int status;
	while( ( status = decoder.Next( f ) ) == 1 )
	{
		if( f.GetFormat() == PlaybackFrame::YUV420P )
			video = pixels( f, video );
		else
			for( int ch = 0; ch < f.Channels(); ++ch )
			{
				auto p = f.Plane( ch );
				for( size_t i = 0; i < f.Samples() * sizeof( float ); ++i )
					audio = ( audio ^ p[i] ) * 16777619u;
			}
	}
	check( !status, "digest" );
	printf( "digest %s video=%08x audio=%08x\n", path, video, audio );
}

int main( int argc, char **argv )
{
	setvbuf( stdout, nullptr, _IOLBF, 0 );
#ifdef PLAYBACK_NATIVE
	system_info sys;
	check( get_system_info( &sys ) == 0, "CPU" );
	int flags = av_get_cpu_flags();
	printf( "playback native cpu=%x ffmpeg=%x\n", sys.nCPUType, flags );
	check( !( flags & AV_CPU_FLAG_MMX ) || ( sys.nCPUType & CPU_FEATURE_MMX ), "MMX" );
	check( !( flags & AV_CPU_FLAG_MMXEXT ) || ( sys.nCPUType & CPU_FEATURE_MMX2 ), "MMXEXT" );
	int xmm = CPU_FEATURE_FXSAVE | CPU_FEATURE_SSE;
	check( !!( flags & AV_CPU_FLAG_SSE ) == ( ( sys.nCPUType & xmm ) == xmm ), "SSE" );
	xmm |= CPU_FEATURE_SSE2;
	check( !!( flags & ( AV_CPU_FLAG_SSE2 | AV_CPU_FLAG_SSE2SLOW ) ) == ( ( sys.nCPUType & xmm ) == xmm ), "SSE2" );
#else
	puts( "playback shared" );
	if( argc == 2 && ( !strcmp( argv[1], "pair" ) || !strcmp( argv[1], "second" ) ) )
	{
		pair( !strcmp( argv[1], "pair" ) );
		return 0;
	}
#endif
	if( argc == 2 && !strcmp( argv[1], "digest" ) )
	{
		digest( "/boot/sample.mp4" );
		digest( "/boot/hd.mp4" );
		digest( "/boot/fullhd.mp4" );
		return 0;
	}
	if( argc == 2 && !strcmp( argv[1], "bench" ) )
	{
		for( int threads = 1; threads <= 2; ++threads )
		{
			measure( "/boot/hd.mp4", threads, 120 );
			measure( "/boot/fullhd.mp4", threads, 60 );
		}
	}
	else
	{
		Playback decoder;
		check( decoder.Open( "/boot/missing.mp4" ) < 0, "missing file" );
		check( decoder.Open( "/boot/broken.mp4" ) < 0, "short file" );
		uint32_t hash = verify( "/boot/sample.mp4", true, true );
		check( verify( "/boot/sample.mkv", true, false ) == hash, "container mismatch" );
		verify( "/boot/sample.m4a", false, true );
	}
	puts( "playback passed" );
	return 0;
}
