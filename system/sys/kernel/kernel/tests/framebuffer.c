/* /dev/graphics/framebuffer (<syllable/framebuffer.h>): the screen that
 * Limine left, which a program maps and draws on while the console steps
 * aside. Fills the screen with red, waits for a line on its input, gives the
 * screen another size, waits again, and gives the screen back, which the
 * console has in the old size then. Runs on the system started from the boot
 * disk (talk_framebuffer.sh), the only one with such a screen.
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
#include "access_fault.h"

#define DEVICE "/dev/graphics/framebuffer"

static uint32_t colour( const struct fb_mode *psMode, int nRed, int nGreen, int nBlue )
{
	return ( ( uint32_t )( nRed >> ( 8 - psMode->fm_nRedSize ) ) << psMode->fm_nRedPos ) |
		( ( uint32_t )( nGreen >> ( 8 - psMode->fm_nGreenSize ) ) << psMode->fm_nGreenPos ) |
		( ( uint32_t )( nBlue >> ( 8 - psMode->fm_nBlueSize ) ) << psMode->fm_nBluePos );
}

static void fill( const struct fb_mode *psMode, uint8_t *pScreen, uint32_t nColour )
{
	uint32_t x, y;

	for ( y = 0; y < psMode->fm_nHeight; ++y )
	{
		uint32_t *pLine = ( uint32_t * )( pScreen + y * psMode->fm_nPitch );

		for ( x = 0; x < psMode->fm_nWidth; ++x )
		{
			pLine[x] = nColour;
		}
	}
}

static const char *set_size( int nFile, uint32_t nWidth, uint32_t nHeight )
{
	struct fb_size sSize = { nWidth, nHeight };

	return ioctl( nFile, FB_IOCTL_SET_SIZE, &sSize ) == 0 ? "set" : strerror( errno );
}

int main( void )
{
	struct fb_mode sMode;
	struct fb_sizes sSizes;
	char zDriver[4096];
	char zLine[16];
	uint8_t *pScreen = NULL;
	area_id hArea;
	size_t nSize;
	pid_t hChild;
	int nFile, nStatus;
	uint32_t i;

	nFile = open( DEVICE, O_RDWR );
	if ( nFile < 0 )
	{
		printf( "open: %s\n", strerror( errno ) );
		return 1;
	}
	if ( ioctl( nFile, FB_IOCTL_GET_MODE, &sMode ) < 0 || ioctl( nFile, FB_IOCTL_GET_SIZES, &sSizes ) < 0 ||
		ioctl( nFile, FB_IOCTL_GET_APPSERVER_DRIVER, zDriver ) < 0 )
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
	uint8_t *pRead = NULL;
	area_id hRead = create_area( "screen reader", ( void ** )&pRead, 4096, AREA_READ, AREA_NO_LOCK );
	if ( hRead < 0 || remap_area( hRead, ( void * )( uintptr_t )sMode.fm_nAddress ) < 0 ||
	     !access_denied( pRead, 1 ) || delete_area( hRead ) < 0 )
		return 1;
	printf( "read-only remap refused a write\n" );
	if ( remap_area( hArea, ( void * )( uintptr_t )sMode.fm_nAddress ) < 0 )
	{
		printf( "remap_area: %s\n", strerror( errno ) );
		return 1;
	}
	pRead = NULL;
	hRead = clone_area( "screen clone", ( void ** )&pRead, AREA_READ, AREA_NO_LOCK, hArea );
	if ( hRead < 0 || !access_denied( pRead, 1 ) ||
	     remap_area( hArea, ( void * )( uintptr_t )sMode.fm_nAddress ) >= 0 || errno != EBUSY ||
	     delete_area( hRead ) < 0 )
		return 1;
	fill( &sMode, pScreen, colour( &sMode, 255, 0, 0 ) );
	printf( "drawn\n" );
	fflush( stdout );
	if ( fgets( zLine, sizeof( zLine ), stdin ) == NULL )
	{
		return 1;
	}

	printf( "sizes" );
	for ( i = 0; i < sSizes.fs_nCount; ++i )
	{
		printf( " %ux%u", sSizes.fs_asSizes[i].fs_nWidth, sSizes.fs_asSizes[i].fs_nHeight );
	}
	printf( "\n801x600: %s\n", set_size( nFile, 801, 600 ) );
	printf( "800x600: %s\n", set_size( nFile, 800, 600 ) );
	ioctl( nFile, FB_IOCTL_GET_MODE, &sMode );
	printf( "now %ux%u, %u bytes a line\n", sMode.fm_nWidth, sMode.fm_nHeight, sMode.fm_nPitch );
	if ( sMode.fm_nPitch * sMode.fm_nHeight <= nSize )
	{
		fill( &sMode, pScreen, colour( &sMode, 0, 0, 255 ) );
	}
	printf( "drawn again\n" );
	fflush( stdout );
	if ( fgets( zLine, sizeof( zLine ), stdin ) == NULL )
	{
		return 1;
	}
	if ( delete_area( hArea ) || close( nFile ) )
		return 1;
	for ( int i = 0; i < 4; ++i )
	{
		nFile = open( DEVICE, O_RDWR );
		if ( nFile < 0 || close( nFile ) )
			return 1;
	}
	printf( "given back\n" );
	return 0;
}
