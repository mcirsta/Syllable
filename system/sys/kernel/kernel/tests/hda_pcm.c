/* Off-image HDA check. Capture with QEMU's WAV backend. */
#include <syllable/hda.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdio.h>
#include <errno.h>

#define CHECK(x) do { if( !( x ) ) { printf( "pcm failure line %d errno %d\n", __LINE__, errno ); return 1; } } while( 0 )

int main( int argc, char **argv )
{
	CHECK( argc == 2 );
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
	CHECK( ioctl( fd, HDA_SET_FORMAT, &fmt ) == 0 );
	CHECK( ioctl( fd, HDA_SET_PERIOD, &period ) < 0 && errno == EBUSY );
	for( int i = 0; i < 5; ++i )
		CHECK( write( fd, pcm, sizeof pcm ) == sizeof pcm );
	CHECK( ioctl( fd, HDA_PAUSE, NULL ) == 0 );
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 && !pos.running && pos.played + pos.queued == 2560 );
	uint64_t paused = pos.played;
	usleep( 90000 );
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 && paused == pos.played );
	CHECK( ioctl( fd, HDA_RESUME, NULL ) == 0 );
	usleep( 150000 );
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 );
	printf( "pcm starvation played=%llu queued=%u underruns=%u errors=%u\n", (unsigned long long)pos.played, pos.queued, pos.underruns, pos.errors );
	CHECK( pos.played == 2560 && pos.underruns == 1 && !pos.errors );
	CHECK( write( fd, pcm, 80 ) == 80 && ioctl( fd, HDA_DRAIN, NULL ) == 0 );
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 && pos.played == 2580 );
	CHECK( write( fd, pcm, sizeof pcm ) == sizeof pcm );
	CHECK( ioctl( fd, HDA_CLEAR, NULL ) == 0 );
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 && !pos.played && !pos.queued );
	for( int i = 0; i < 93; ++i )
		CHECK( write( fd, pcm, sizeof pcm ) == sizeof pcm );
	CHECK( write( fd, pcm, 384*4 ) == 384*4 );
	CHECK( ioctl( fd, HDA_DRAIN, NULL ) == 0 );
	CHECK( ioctl( fd, HDA_POSITION, &pos ) == 0 );
	printf( "pcm played=%llu queued=%u underruns=%u errors=%u\n", (unsigned long long)pos.played, pos.queued, pos.underruns, pos.errors );
	CHECK( pos.played == 48000 && !pos.queued && !pos.running && !pos.errors && !pos.underruns );
	close( fd );
	puts( "pcm passed" );
}
