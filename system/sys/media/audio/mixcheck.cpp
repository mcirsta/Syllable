/* Off-image only. Uses the production mixer with either QEMU HDA or a
 * timed sink for VMs without sound. No sound server overrides in init. */
#include "protocol.h"
#include <syllable/sysinfo.h>
#include <syllable/threads.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>
#ifdef MIX_TRACE
#include <grp.h>
#include <poll.h>
#endif
#include <signal.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace os;
#define CHECK(x) do { if( !( x ) ) { printf( "mix failure line %d: %s errno=%d\n", __LINE__, #x, errno ); exit( 1 ); } } while( 0 )
static const char testPath[] = "/run/audio-test";
static const char *path = testPath;
using Output = std::unique_ptr<AudioOutput>;
static Output stream() { return Output( AudioOutput::Shared( path ) ); }
static int64_t now()
{
	timespec t;
	clock_gettime( CLOCK_MONOTONIC, &t );
	return int64_t( t.tv_sec )*1000000 + t.tv_nsec/1000;
}

// Same +2% skew as videotest. Account only for submitted frames.
class Timed final : public AudioOutput
{
	int period = 512, report;
	int64_t start = 0, base = 0, sent = 0;
	static constexpr int speed = 48960;
public:
	explicit Timed( int pipe = -1 ) : report( pipe ) {}
	int SetPeriod( int n ) override { period = n; return 0; }
	int Period() const override { return period; }
	int Open( int ) override { Flush(); return 48000; }
	int Flush() override { start = base = sent = 0; return 0; }
	int Pause( bool ) override { return -ENOTSUP; }
	void Close() override {}
	int Position( AudioPosition &pos ) override
	{
		auto t = now();
		int64_t cursor = start ? std::min( sent, base + ( t-start )*speed/1000000 ) : base;
		if( cursor == sent )
		{
			base = sent;
			start = 0;
		}
		pos = { uint64_t( cursor ), t, uint32_t( sent-cursor ), 0, start != 0 };
		return 0;
	}
	int Write( const int16_t *pcm, int n ) override
	{
		if( report >= 0 && sent == 3*period )
			CHECK( write( report, pcm, 4 ) == 4 );
		AudioPosition pos;
		Position( pos );
		sent += n;
		if( !start && sent-base >= period*3 )
			start = now();
		if( sent-base > 5*period && start )
		{
			auto delay = start + ( sent-base-5*period )*1000000/speed - now();
			if( delay > 0 )
				usleep( delay );
		}
		return 0;
	}
	int Drain() override
	{
		auto delay = ( start ? start : now() ) + ( ( sent-base )*1000000+speed-1 )/speed - now();
		if( delay > 0 )
			usleep( delay );
		base = sent;
		start = 0;
		return 0;
	}
};

static pid_t server( int report = -1, bool real = false )
{
	sockaddr_un addr{};
	addr.sun_family = AF_UNIX;
	strcpy( addr.sun_path, testPath );
	int fd = socket( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0 );
	CHECK( fd >= 0 && bind( fd, (sockaddr *)&addr, sizeof addr ) == 0 && listen( fd, 16 ) == 0 );
	auto pid = fork();
	CHECK( pid >= 0 );
	if( !pid )
	{
#ifdef MIX_TRACE
		if( audio::reportPipe[0] >= 0 )
			close( audio::reportPipe[0] );
#endif
		setpriority( PRIO_PROCESS, 0, -10 );
		if( real )
		{
			Output device( AudioOutput::DirectDevice() );
			CHECK( device );
			_exit( audio::run( fd, *device ) );
		}
		Timed device( report );
		_exit( audio::run( fd, device ) );
	}
	close( fd );
	return pid;
}

static void stop( pid_t pid )
{
	CHECK( kill( pid, SIGKILL ) == 0 );
	CHECK( waitpid( pid, nullptr, 0 ) == pid );
	CHECK( unlink( testPath ) == 0 );
}

static int16_t samples[8192];
static void arithmetic()
{
	int pipefd[2];
	CHECK( pipe( pipefd ) == 0 );
	auto pid = server( pipefd[1] );
	close( pipefd[1] );
	auto a = stream(), b = stream();
	for( int test = 0; test < 5; ++test )
	{
		CHECK( a->Open( 48000 ) == 48000 && b->Open( 48000 ) == 48000 );
		CHECK( a->Gain( test == 1 ? 50 : 100, test == 2 ) == 0 );
		CHECK( b->Gain( 100, test == 4 ) == 0 );
		CHECK( a->Gain( test == 1 ? 50 : 100, test == 3, true ) == 0 );
		CHECK( a->Write( samples, 2560 ) == 0 && b->Write( samples, 1536 ) == 0 );
		CHECK( a->Drain() == 0 && b->Drain() == 0 );
		int16_t pair[2];
		CHECK( read( pipefd[0], pair, 4 ) == 4 );
		int level[] = { 32768, 15000, 20000, 0, 20000 };
		CHECK( pair[0] == std::min( 32767, level[test] ) && pair[1] == -level[test] );
		a->Close();
		b->Close();
	}
	close( pipefd[0] );
	CHECK( a->Open( 48000 ) == 48000 );
	stop( pid );
	CHECK( a->Write( samples, 64 ) < 0 );
	puts( "mix arithmetic and server death passed" );
}

// Run only on an isolated test disk. Observe the actual activated service.
static int daemonPid()
{
	thread_info info{};
	while( get_next_thread_info( &info ) > 0 )
		if( !strcmp( info.ti_process_name, "audiod" ) )
			return info.ti_pid;
	return -1;
}

static void lifecycle()
{
	int pid = daemonPid();
	CHECK( pid > 0 );
	sleep( 12 );
	CHECK( daemonPid() < 0 );
	auto a = stream();
	auto start = now();
	CHECK( a->Open( 48000 ) == 48000 && daemonPid() > 0 && daemonPid() != pid );
	printf( "mix reactivated_us=%lld\n", (long long)( now()-start ) );
	CHECK( !a->Write( samples, 81 ) && !a->Drain() );
	CHECK( !a->Pause( true ) );
	thread_info before{}, after{};
	int id = daemonPid();
	while( get_next_thread_info( &before ) > 0 && before.ti_pid != id )
		continue;
	CHECK( before.ti_pid == id );
	id = before.ti_thread_id;
	usleep( 50000 );
	CHECK( !get_thread_info( id, &before ) );
	usleep( 250000 );
	CHECK( !get_thread_info( id, &after ) );
	CHECK( before.ti_waits == after.ti_waits );
	puts( "mix paused without wakeups" );
}

static void protocol()
{
	sockaddr_un addr{};
	addr.sun_family = AF_UNIX;
	strcpy( addr.sun_path, path );
	int fd = socket( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0 );
	CHECK( fd >= 0 && connect( fd, (sockaddr *)&addr, sizeof addr ) == 0 );
	audio::Request request{ audio::Open, 512 };
	audio::Reply reply;
	CHECK( write( fd, &request, 3 ) == 3 );
	CHECK( write( fd, (char *)&request+3, sizeof request-3 ) == sizeof request-3 );
	CHECK( read( fd, &reply, sizeof reply ) == sizeof reply && reply.result == 48000 );
	void *ptr = nullptr;
	CHECK( clone_area( "bad", &ptr, AREA_READ | AREA_WRITE, AREA_NO_LOCK, reply.status ) < 0 );
	CHECK( clone_area( "bad", &ptr, AREA_READ | AREA_EXEC, AREA_NO_LOCK, reply.data ) < 0 );
	request = { audio::Push, audio::capacity+1 };
	CHECK( write( fd, &request, sizeof request ) == sizeof request );
	CHECK( read( fd, &reply, sizeof reply ) == sizeof reply && reply.result == -EINVAL );
	close( fd );
	puts( "mix grants and request bounds passed" );
}

static void controls()
{
	auto a = stream(), b = stream();
	auto start = now();
	int rate = a->Open( 48000 );
	auto cold = now()-start;
	start = now();
	CHECK( rate == 48000 && b->SetPeriod( 128 ) == 0 && b->Open( 44100 ) == rate && b->Period() == 512 );
	printf( "mix open_us=%lld join_us=%lld rate=%d\n", (long long)cold, (long long)( now()-start ), rate );

	CHECK( a->Write( samples, 2560 ) == 0 && a->Pause( true ) == 0 );
	AudioPosition paused, pos;
	CHECK( !a->Position( paused ) && !paused.running );
	PCMConverter mono( 44100, 1, rate );
	for( int i = 0; i < 10; ++i )
		CHECK( !mono.Write( *b, samples, 441 ) );
	CHECK( !b->Drain() && !b->Position( pos ) && pos.played == 4800 && !pos.queued );
	CHECK( !a->Position( pos ) && pos.played == paused.played );
	CHECK( !a->Pause( false ) && !a->Drain() && !a->Position( pos ) && pos.played == 2560 );
	CHECK( !b->Write( samples, 2048 ) && !a->Flush() && !a->Position( pos ) && !pos.played && !pos.queued );
	CHECK( !a->Write( samples, 17 ) && !a->Drain() && !a->Position( pos ) && pos.played == 17 );
	CHECK( !b->Drain() && !b->Position( pos ) && pos.played == 6848 );
	auto pid = fork();
	CHECK( pid >= 0 );
	if( !pid )
	{
		if( !strcmp( path, "/run/audio" ) && !getuid() )
			CHECK( setgid( 1000 ) == 0 && setuid( 1000 ) == 0 );
		auto crash = stream();
		_exit( crash->Open( 48000 ) == rate && !crash->Write( samples, 2000 ) ? 0 : 1 );
	}
	int status;
	CHECK( waitpid( pid, &status, 0 ) == pid && !status );
	CHECK( !a->Write( samples, 333 ) && !a->Drain() && !a->Position( pos ) && pos.played == 350 );
	CHECK( !a->Flush() && !a->Write( samples, 2048 ) );
	usleep( 90000 );
	CHECK( !a->Position( pos ) && pos.played == 2048 && !pos.running );
	CHECK( !a->Write( samples, 100 ) && !a->Drain() && !a->Position( pos ) && pos.played == 2148 );
	puts( "mix controls, conversion, short sound, starvation and client death passed" );
}

// Distinguish a missing producer from a device with no samples left.
// Keep the peer supplied while one active stream stops sending.
static void events()
{
	auto a = stream(), b = stream();
	int hz = a->Open( 48000 );
	CHECK( hz > 0 && b->Open( hz ) == hz );
	AudioPosition p;
	CHECK( !a->Write( samples, 17 ) && !a->Drain() && !a->Position( p ) );
	CHECK( p.played == 17 && !p.underruns && !p.events.primes && p.events.drains == 1 );
	CHECK( !a->Flush() && !a->Position( p ) && !p.events.drains && !p.events.primes );
	CHECK( !a->Write( samples, 1536 ) && !b->Write( samples, 4096 ) );
	CHECK( !b->Drain() && !a->Position( p ) );
	printf( "isolated starvation device=%u starve=%u empty=%u primes=%u\n",
	        p.events.deviceUnderruns, p.events.starvations, p.events.emptyStops, p.events.primes );
	CHECK( p.played == 1536 && p.underruns == 1 && p.events.starvations == 1 && p.events.primes == 1 );
	CHECK( !a->Write( samples, 2048 ) );
	usleep( 150000 );
	CHECK( !a->Position( p ) && p.played == 3584 && !p.queued );
	CHECK( p.events.primes == 2 && p.underruns == 2 && p.events.starvations == 1 );
	CHECK( !strcmp( path, testPath ) ? p.events.emptyStops == 1 : p.events.deviceUnderruns == 1 );
	CHECK( !a->Flush() && !a->Position( p ) && !p.underruns && !p.events.primes );
	puts( "events passed" );
}

static void bench( int count, int period, AudioOutput *direct = nullptr, int seconds = 1 )
{
	Output clients[audio::limit];
	std::thread threads[audio::limit];
	int rate = 0;
	auto opened = now();
	AudioPosition positions[audio::limit];
	std::atomic<int> waiting{ 0 };
	std::atomic<bool> go{ false };
	for( int i = 0; i < count; ++i )
	{
		if( !direct )
			clients[i] = stream();
		auto out = direct ? direct : clients[i].get();
		CHECK( !out->SetPeriod( period ) );
		int hz = out->Open( 48000 );
		CHECK( ( hz == 44100 || hz == 48000 ) && ( !i || hz == rate ) && out->Period() == period );
		rate = hz;
		threads[i] = std::thread( [&,out,i,hz] {
			++waiting;
			while( !go )
				usleep( 200 );
			for( int n = 0; n < hz*seconds; n += period )
				CHECK( !out->Write( samples, std::min( period, hz*seconds-n ) ) );
			CHECK( !out->Drain() && !out->Position( positions[i] ) );
		} );
	}
	while( waiting < count )
		usleep( 200 );
	if( count == audio::limit )
		CHECK( stream()->Open( 48000 ) < 0 );
	system_info before, after;
	get_system_info( &before );
	auto start = now();
	go = true;
	unsigned gaps = 0;
	AudioEvents events;
	for( int i = 0; i < count; ++i )
	{
		threads[i].join();
		CHECK( positions[i].played == unsigned( rate*seconds ) && !positions[i].queued );
		gaps += positions[i].underruns;
		auto &e = positions[i].events;
		events.deviceUnderruns += e.deviceUnderruns;
		events.starvations += e.starvations;
		events.emptyStops += e.emptyStops;
		events.primes += e.primes;
		events.drains += e.drains;
	}
	auto elapsed = now()-start;
	get_system_info( &after );
	int64_t active = 0;
	for( int i = 0; i < after.nCPUCount; ++i )
		active += after.asCPUInfo[i].nActiveTime-before.asCPUInfo[i].nActiveTime;
	CHECK( gaps == events.deviceUnderruns + events.starvations + events.emptyStops );
	printf( "mix %s n=%d period=%d ms=%.1f cpu=%.2f gaps=%u rate=%d setup_us=%lld device=%u starve=%u empty=%u primes=%u drains=%u\n", direct ? "direct" : "shared",
	        count, period, elapsed/1e3, 100.0*active/(elapsed*after.nCPUCount), gaps, rate, (long long)( start-opened ),
	        events.deviceUnderruns, events.starvations, events.emptyStops, events.primes, events.drains );
#ifdef MIX_TRACE
	fflush( stdout );
#endif
	if( direct )
		direct->Close();
}

int main( int argc, char **argv )
{
	for( int i = 0; i < 8192; ++i )
		samples[i] = i%2 ? -20000 : 20000;
#ifdef MIX_TRACE
	if( argc == 2 && !strcmp( argv[1], "--refill" ) )
	{
		CHECK( pipe( audio::reportPipe ) == 0 );
		auto pid = server( -1, true );
		close( audio::reportPipe[1] );
		for( int count : { 1, 8 } )
		{
			bench( count, 512, nullptr, 5 );
			pollfd fd{ audio::reportPipe[0], POLLIN, 0 };
			char ack;
			CHECK( poll( &fd, 1, 5000 ) == 1 && read( fd.fd, &ack, 1 ) == 1 && ack == '!' );
		}
		close( audio::reportPipe[0] );
		stop( pid );
		puts( "refill passed" );
		return 0;
	}
#endif
	bool trace = false;
#ifdef MIX_TRACE
	trace = argc == 2 && ( !strcmp( argv[1], "--trace" ) || !strcmp( argv[1], "--trace-timed" ) );
#endif
	if( trace || ( argc == 2 && ( !strcmp( argv[1], "--video" ) || !strcmp( argv[1], "--pace" ) ) ) ||
	    ( ( argc == 2 || argc == 3 ) && !strcmp( argv[1], "--player" ) ) )
	{
#ifdef MIX_TRACE
		if( trace ) CHECK( !pipe( audio::reportPipe ) );
#endif
		auto pid = server( -1, trace && !strcmp( argv[1], "--trace" ) );
		// In the disposable guest the private listener belongs to the test
		// account. Only the player drops privileges, just before exec.
#ifdef MIX_TRACE
		char fd[16];
		if( trace )
		{
			close( audio::reportPipe[1] );
			snprintf( fd, sizeof fd, "%d", audio::reportPipe[0] );
		}
		bool user = trace && getenv( "PACE_USER" );
		if( user )
			CHECK( chown( testPath, 1000, 1000 ) == 0 );
#endif
		auto child = fork();
		CHECK( child >= 0 );
		if( !child )
		{
#ifdef MIX_TRACE
			if( user )
				CHECK( !setgroups( 0, nullptr ) && !setgid( 1000 ) && !setuid( 1000 ) );
#endif
			if( !strcmp( argv[1], "--player" ) )
				execl( "/boot/playercheck", "playercheck", "--mixed", argv[2], nullptr );
#ifdef MIX_TRACE
			else if( trace )
				execl( "/boot/pacetrace", "pacetrace", "--mixed", fd, nullptr );
#endif
			else if( !strcmp( argv[1], "--pace" ) )
				execl( "/boot/pacecheck", "pacecheck", "--mixed", nullptr );
			else
				execl( "/boot/videotest", "videotest", "--mixed", nullptr );
			_exit( 1 );
		}
#ifdef MIX_TRACE
		if( trace ) close( audio::reportPipe[0] );
#endif
		int status;
		CHECK( waitpid( child, &status, 0 ) == child );
		stop( pid );
		return status != 0;
	}
	if( argc == 2 && ( !strcmp( argv[1], "--events" ) || !strcmp( argv[1], "--events-timed" ) ) )
	{
		bool timed = !strcmp( argv[1], "--events-timed" );
		pid_t pid = timed ? server() : -1;
		if( !timed )
			path = "/run/audio";
		events();
		if( timed )
			stop( pid );
		return 0;
	}
	if( argc == 2 && !strcmp( argv[1], "--select" ) )
	{
		path = "/run/audio";
		AudioDevice list[16];
		int count = AudioOutput::Devices( list, 16 );
		CHECK( count >= 0 && count <= 16 && count == AudioOutput::Devices( nullptr, 0 ) );
		auto bad = stream();
		CHECK( bad->SelectDevice( -2 ) == -EINVAL && !bad->SelectDevice( 99999 ) );
		CHECK( bad->Open( 48000 ) == -ENODEV );
		for( int i = 0; i < count; ++i )
		{
			auto out = stream(), other = stream();
			CHECK( !out->SelectDevice( list[i].id ) );
			int rate = out->Open( 48000 );
			CHECK( rate == ( list[i].hz48000 ? 48000 : 44100 ) && out->Device() == list[i].id );
			CHECK( out->SelectDevice( -1 ) == -EBUSY );
			CHECK( !other->SelectDevice( count > 1 ? list[(i+1)%count].id : 99999 ) );
			CHECK( other->Open( 48000 ) == -EBUSY );
			CHECK( !other->SelectDevice( -1 ) && other->Open( 48000 ) == rate && other->Device() == out->Device() );
			CHECK( !out->Write( samples, 2048 ) && !out->Drain() );
			printf( "selected %s #%d rate=%d\n", list[i].name, out->Device(), rate );
			other->Close();
			out->Close();
			usleep( 100000 );
		}
		printf( "selection passed count=%d\n", count );
		return 0;
	}
	if( argc == 2 && !strcmp( argv[1], "--steady" ) )
	{
		path = "/run/audio";
		for( int i = 0; i < 3; ++i )
			for( int count : { 1, 8 } )
				bench( count, 512, nullptr, 5 );
		puts( "steady passed" );
		return 0;
	}
	if( argc == 2 && !strcmp( argv[1], "--device" ) )
	{
		path = "/run/audio";
		Output direct( AudioOutput::DirectDevice() );
		bench( 1, 512, direct.get() );
		for( int count : { 1, 2, 4, 8, 16 } )
			bench( count, 512 );
		for( int n : { 256, 128 } )
			bench( 1, n );
		puts( "device passed" );
		return 0;
	}
	bool hda = argc == 2 && !strcmp( argv[1], "--hda" );
	pid_t pid = -1;
	if( hda )
	{
		path = "/run/audio";
		CHECK( daemonPid() < 0 );
		controls();
		path = testPath;
	}
	arithmetic();
	if( hda )
		path = "/run/audio";
	else
	{
		CHECK( Output( AudioOutput::Create() )->Open( 48000 ) == -ENODEV );
		pid = server();
		controls();
	}
	protocol();
	usleep( 50000 );
	Output direct( hda ? AudioOutput::DirectDevice() : new Timed );
	bench( 1, 512, direct.get() );
	for( int count : { 1, 2, 4, 8, 16 } )
		bench( count, 512 );
	for( int n : { 256, 128 } )
	{
		bench( 1, n );
		auto sound = stream();
		CHECK( sound->SetPeriod( n ) == 0 && sound->Open( 48000 ) == 48000 && sound->Period() == n );
		auto start = now();
		CHECK( !sound->Write( samples, 3*n ) && !sound->Drain() );
		printf( "mix three periods=%d drained_us=%lld\n", n, (long long)( now()-start ) );
	}
	if( hda )
		lifecycle();
	else
		stop( pid );
	puts( "mix passed" );
}
