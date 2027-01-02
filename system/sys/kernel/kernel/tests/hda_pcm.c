/* Off-image HDA check. Capture with QEMU's WAV backend. */
#include <syllable/hda.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdio.h>
#include <errno.h>
#include <signal.h>
#include <poll.h>
#include <string.h>
#include <sys/wait.h>

static volatile sig_atomic_t caught;
static void interrupt( int signal ) { caught = 1; }

#define CHECK(x) do { if( !( x ) ) { printf( "pcm failure line %d errno %d\n", __LINE__, errno ); return 1; } } while( 0 )

int main( int argc, char **argv )
{
	CHECK( argc == 2 || argc == 3 );
	int query = open( argv[1], O_RDONLY );
	HDAOutputInfo_s info;
	CHECK( query >= 0 && !ioctl( query, HDA_GET_OUTPUT_INFO, &info ) );
	CHECK( info.routes && info.rates && info.codec < 15 && ( info.codec_mask & ( 1u << info.codec ) ) );
	printf( "pcm %s #%d stream=%u codec=%x address=%u routes=%x rates=%x\n", info.name,
	        info.device, info.stream, info.codec_id, info.codec, info.routes, info.rates );
	CHECK( ioctl( query, HDA_CLEAR, NULL ) < 0 && ioctl( query, HDA_CODEC_READ, NULL ) < 0 );
	close( query );
	int fd = open( argv[1], O_WRONLY );
	CHECK( fd >= 0 );
	CHECK( open( argv[1], O_WRONLY ) < 0 && errno == EBUSY );
	HDAFormat_s fmt = { 2, 48000, 16 };
	HDAPosition_s pos = { 0 };
	int16_t pcm[1024];
	for( int i = 0; i < 512; ++i )
	{
		pcm[2*i] = i % 64 < 32 ? 8192 : -8192;
		pcm[2*i+1] = i % 32 < 16 ? 4096 : -4096;
	}
	CHECK( write( fd, pcm, sizeof pcm ) < 0 );
	uint32_t period = 300;
	CHECK( ioctl( fd, HDA_SET_PERIOD, &period ) < 0 && errno == EINVAL );
	period = 512;
	CHECK( ioctl( fd, HDA_SET_PERIOD, &period ) == 0 );
	if( !( info.rates & HDA_48000 ) )
		fmt.nSampleRate = 44100;
	if( argc == 3 && !strcmp( argv[2], "--stuck" ) )
	{
		period = 128;
		CHECK( !ioctl( fd, HDA_SET_PERIOD, &period ) );
		CHECK( ioctl( fd, HDA_SET_FORMAT, &fmt ) < 0 && errno == EIO );
		CHECK( !close( fd ) && open( argv[1], O_WRONLY ) < 0 && errno == EIO );
		puts( "permanent codec failure bounded" );
		return 0;
	}
	CHECK( ioctl( fd, HDA_SET_FORMAT, &fmt ) == 0 );
	if( argc == 3 && !strcmp( argv[2], "--commands" ) )
	{
		CHECK( !ioctl( fd, HDA_CLEAR, NULL ) );
		CHECK( write( fd, pcm, sizeof pcm ) == sizeof pcm && !ioctl( fd, HDA_DRAIN, NULL ) );
		CHECK( !ioctl( fd, HDA_POSITION, &pos ) && pos.played == 512 && !pos.queued );
		puts( "late codec replies passed" );
		CHECK( ioctl( fd, HDA_CLEAR, NULL ) < 0 && errno == EIO );
		CHECK( ioctl( fd, HDA_POSITION, &pos ) < 0 && errno == EIO );
		CHECK( write( fd, pcm, sizeof pcm ) < 0 && errno == EIO );
		CHECK( !close( fd ) );
		fd = open( argv[1], O_WRONLY );
		CHECK( fd >= 0 && !ioctl( fd, HDA_SET_FORMAT, &fmt ) );
		CHECK( write( fd, pcm, sizeof pcm ) == sizeof pcm && !ioctl( fd, HDA_DRAIN, NULL ) );
		CHECK( !ioctl( fd, HDA_POSITION, &pos ) && pos.played == 512 && !pos.queued && !pos.errors );
		CHECK( !close( fd ) );
		puts( "codec reopen and format retry passed" );
		return 0;
	}
	CHECK( ioctl( fd, HDA_SET_PERIOD, &period ) < 0 && errno == EBUSY );
	for( int i = 0; i < 5; ++i )
		CHECK( write( fd, pcm, sizeof pcm ) == sizeof pcm );
	CHECK( ioctl( fd, HDA_PAUSE, NULL ) == 0 );
	if( argc == 3 && !strcmp( argv[2], "--suspend" ) )
	{
		struct pollfd waiter = { fd, POLLOUT, 0 };
		CHECK( !poll( &waiter, 1, 0 ) );
		pid_t child = fork();
		CHECK( child >= 0 );
		if( !child )
		{
			usleep( 20000 );
			_exit( !( ioctl( fd, HDA_POSITION, &pos ) < 0 && errno == EIO ) );
		}
		int status;
		CHECK( poll( &waiter, 1, 2000 ) == 1 && waiter.revents == POLLOUT );
		CHECK( waitpid( child, &status, 0 ) == child && !status );
		CHECK( ioctl( fd, HDA_POSITION, &pos ) < 0 && errno == EIO );
		CHECK( write( fd, pcm, sizeof pcm ) < 0 && errno == EIO );
		CHECK( !close( fd ) );
		fd = open( argv[1], O_WRONLY );
		CHECK( fd >= 0 && !ioctl( fd, HDA_SET_FORMAT, &fmt ) );
		CHECK( write( fd, pcm, sizeof pcm ) == sizeof pcm && !ioctl( fd, HDA_DRAIN, NULL ) );
		CHECK( !ioctl( fd, HDA_POSITION, &pos ) && pos.played == 512 && !pos.queued && !pos.errors );
		CHECK( !close( fd ) );
		puts( "paused suspend and reopen passed" );
		return 0;
	}
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 && !pos.running && pos.played + pos.queued == 2560 );
	struct pollfd waits[2] = { { fd, POLLOUT, 0 }, { fd, POLLOUT, 0 } };
	CHECK( poll( waits, 2, 0 ) == 0 && poll( waits, 2, 5 ) == 0 );
	uint64_t paused = pos.played;
	usleep( 90000 );
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 && paused == pos.played );
	CHECK( ioctl( fd, HDA_RESUME, NULL ) == 0 );
	CHECK( poll( waits, 2, 500 ) == 2 );
	CHECK( waits[0].revents == POLLOUT && waits[1].revents == POLLOUT );
	CHECK( !ioctl( fd, HDA_POSITION, &pos ) && pos.queued <= 2*period );
	usleep( 150000 );
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 );
	printf( "pcm starvation played=%llu queued=%u underruns=%u errors=%u\n", (unsigned long long)pos.played, pos.queued, pos.underruns, pos.errors );
	CHECK( pos.played == 2560 && pos.underruns == 1 && !pos.errors );
	CHECK( write( fd, pcm, 80 ) == 80 && ioctl( fd, HDA_DRAIN, NULL ) == 0 );
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 && pos.played == 2580 );
	CHECK( write( fd, pcm, sizeof pcm ) == sizeof pcm );
	/* Clear cancels a pause and must wake a registered waiter. */
	CHECK( !ioctl( fd, HDA_PAUSE, NULL ) && !poll( waits, 1, 0 ) );
	pid_t reset = fork();
	CHECK( reset >= 0 );
	if( !reset )
	{
		usleep( 20000 );
		_exit( ioctl( fd, HDA_CLEAR, NULL ) != 0 );
	}
	int resetStatus;
	CHECK( poll( waits, 1, 1000 ) == 1 && waits[0].revents == POLLOUT );
	CHECK( waitpid( reset, &resetStatus, 0 ) == reset && !resetStatus );
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 && !pos.played && !pos.queued );
	CHECK( poll( waits, 1, 0 ) == 1 && waits[0].revents == POLLOUT );
	for( int i = 0; i < 93; ++i )
		CHECK( write( fd, pcm, sizeof pcm ) == sizeof pcm );
	CHECK( write( fd, pcm, 384*4 ) == 384*4 );
	CHECK( ioctl( fd, HDA_DRAIN, NULL ) == 0 );
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 );
	printf( "pcm played=%llu queued=%u underruns=%u errors=%u\n", (unsigned long long)pos.played, pos.queued, pos.underruns, pos.errors );
	CHECK( pos.played == 48000 && !pos.queued && !pos.running && !pos.errors && !pos.underruns );
	if( argc == 3 && !strcmp( argv[2], "--signal" ) )
	{
		static int16_t block[65536];
		struct sigaction sa = { .sa_handler = interrupt };
		CHECK( !sigaction( SIGUSR1, &sa, NULL ) );
		CHECK( !ioctl( fd, HDA_CLEAR, NULL ) );
		pid_t parent = getpid(), child = fork();
		CHECK( child >= 0 );
		if( !child )
		{
			usleep( 40000 );
			_exit( kill( parent, SIGUSR1 ) != 0 );
		}
		ssize_t bytes = write( fd, block, sizeof block );
		int status;
		CHECK( waitpid( child, &status, 0 ) == child && !status && caught );
		printf( "pcm interrupted after %d bytes\n", (int)bytes );
		CHECK( bytes > 0 && bytes < sizeof block && !( bytes % 4 ) );
		CHECK( !ioctl( fd, HDA_DRAIN, NULL ) && !ioctl( fd, HDA_POSITION, &pos ) );
		CHECK( pos.played == bytes/4 && !pos.queued && !pos.errors );
	}
	close( fd );
	puts( "pcm passed" );
}
