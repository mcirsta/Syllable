/* /dev/graphics/framebuffer (<syllable/framebuffer.h>): the screen that
 * Limine left, which a program maps and draws on while the console steps
 * aside. Fills the screen with red, waits for a line on its input, and
 * gives the screen back. Runs on the system started from the boot disk
 * (framebuffer_test.cmake), the only one with such a screen.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <syllable/areas.h>
#include <syllable/framebuffer.h>

#define DEVICE "/dev/graphics/framebuffer"

static uint32_t colour( const struct fb_mode *psMode, int nRed, int nGreen, int nBlue )
{
	return ( ( uint32_t )( nRed >> ( 8 - psMode->fm_nRedSize ) ) << psMode->fm_nRedPos ) |
		( ( uint32_t )( nGreen >> ( 8 - psMode->fm_nGreenSize ) ) << psMode->fm_nGreenPos ) |
		( ( uint32_t )( nBlue >> ( 8 - psMode->fm_nBlueSize ) ) << psMode->fm_nBluePos );
}

int main( void )
{
	struct fb_mode sMode;
	char zDriver[4096];
	char zLine[16];
	uint8_t *pScreen = NULL;
	area_id hArea;
	size_t nSize;
	pid_t hChild;
	int nFile, nStatus, x, y;

	nFile = open( DEVICE, O_RDWR );
	if ( nFile < 0 )
	{
		printf( "open: %s\n", strerror( errno ) );
		return 1;
	}
	if ( ioctl( nFile, FB_IOCTL_GET_MODE, &sMode ) < 0 || ioctl( nFile, FB_IOCTL_GET_APPSERVER_DRIVER, zDriver ) < 0 )
	{
		printf( "ioctl: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "mode %ux%u, %u bits, pitch ok %d, address ok %d, driver \"%s\"\n", sMode.fm_nWidth, sMode.fm_nHeight, sMode.fm_nBpp,
		sMode.fm_nPitch >= sMode.fm_nWidth * 4, sMode.fm_nAddress != 0, zDriver );
	printf( "second open: %s\n", open( DEVICE, O_RDWR ) < 0 && errno == EBUSY ? "EBUSY" : "allowed" );

	nSize = ( ( size_t )sMode.fm_nPitch * sMode.fm_nHeight + 4095 ) & ~( size_t )4095;
	hArea = create_area( "framebuffer_test", ( void ** )&pScreen, nSize, AREA_READ | AREA_WRITE | AREA_WRCOMB, AREA_NO_LOCK );
	if ( hArea < 0 )
	{
		printf( "create_area: %s\n", strerror( errno ) );
		return 1;
	}
	/* mapping physical memory is the super user's */
	hChild = fork();
	if ( hChild == 0 )
	{
		if ( setuid( 1000 ) != 0 )
		{
			_exit( 2 );
		}
		_exit( remap_area( hArea, ( void * )( uintptr_t )sMode.fm_nAddress ) < 0 && errno == EPERM ? 0 : 1 );
	}
	waitpid( hChild, &nStatus, 0 );
	printf( "remap_area by another user: %s\n", WEXITSTATUS( nStatus ) == 0 ? "EPERM" : "allowed" );
	if ( remap_area( hArea, ( void * )( uintptr_t )sMode.fm_nAddress ) < 0 )
	{
		printf( "remap_area: %s\n", strerror( errno ) );
		return 1;
	}
	for ( y = 0; y < ( int )sMode.fm_nHeight; ++y )
	{
		uint32_t *pLine = ( uint32_t * )( pScreen + y * sMode.fm_nPitch );

		for ( x = 0; x < ( int )sMode.fm_nWidth; ++x )
		{
			pLine[x] = colour( &sMode, 255, 0, 0 );
		}
	}
	printf( "drawn\n" );
	fflush( stdout );
	if ( fgets( zLine, sizeof( zLine ), stdin ) == NULL )
	{
		return 1;
	}
	delete_area( hArea );
	close( nFile );
	printf( "given back\n" );
	return 0;
}
