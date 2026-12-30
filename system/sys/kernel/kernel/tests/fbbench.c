/* Manual benchmark on a text-mode disk. Milliseconds per batch, warm up
 * in round zero. Measure writes separately from display notifications. */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <syllable/areas.h>
#include <syllable/framebuffer.h>
#include <syllable/hv_video.h>

static double now( void )
{
	struct timespec t;
	clock_gettime( CLOCK_MONOTONIC, &t );
	return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
}

int main( void )
{
	struct hv_video_info info;
	struct fb_mode mode;
	uint32_t base, bytes;
	int fd = open( "/dev/graphics/hv_video", O_RDWR );
	int hv = fd >= 0;

	if ( hv )
	{
		if ( ioctl( fd, HV_VIDEO_GET_INFO, &info ) || info.hi_nDefault >= info.hi_nModes )
			return 1;
		struct hv_video_mode *m = &info.hi_asModes[info.hi_nDefault];
		base = info.hi_nAddress;
		bytes = m->hm_nWidth * m->hm_nHeight * 4;
		if ( bytes > info.hi_nSize || ioctl( fd, HV_VIDEO_SET_MODE, m ) )
			return 1;
	}
	else
	{
		fd = open( "/dev/graphics/framebuffer", O_RDWR );
		if ( fd < 0 || ioctl( fd, FB_IOCTL_GET_MODE, &mode ) )
			return 1;
		base = mode.fm_nAddress;
		bytes = mode.fm_nPitch * mode.fm_nHeight;
	}
	/* Get well above the clock tick on a hardware-backed VM. */
	int passes = hv ? 256 : 16;
	printf( "fb %s %u bytes at %x, %d passes\n", hv ? "hv_video" : "framebuffer", bytes, base, passes );
	void *source = malloc( bytes );
	if ( !source || !bytes || ( base & 4095 ) )
		return 1;
	memset( source, 0x79, bytes );
	for ( int i = 0; i < 8; ++i )
	{
		void *screen = NULL;
		double a = now();
		area_id area = create_area( "fbbench", &screen, ( bytes + 4095 ) & ~4095u,
			AREA_READ | AREA_WRITE | AREA_WRCOMB, AREA_NO_LOCK );
		if ( area < 0 || remap_area( area, ( void * )base ) )
			return 1;
		double b = now();
		for ( int j = 0; j < passes; ++j )
		{
			memset( screen, j * 8, bytes );
			__sync_synchronize();
		}
		double c = now();
		for ( int j = 0; j < passes; ++j )
		{
			memcpy( screen, source, bytes );
			__sync_synchronize();
		}
		double d = now();
		if ( delete_area( area ) )
			return 1;
		printf( "fbtime %d %.3f %.3f %.3f %.3f\n", i, b - a, c - b, d - c, now() - d );
	}
	free( source );
	close( fd );
	puts( "fbbench passed" );
	return 0;
}
