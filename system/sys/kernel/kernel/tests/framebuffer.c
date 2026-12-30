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
#include <stdbool.h>
#include "../inc/mtrr.h"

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

/* SeaBIOS protects its PCI window with a UC range. Also test what would
 * be programmed on a machine that leaves the display uncovered. */
static int check_ranges( void )
{
	struct i3MTRRDescrTable table = { .nNumDesc = 3 };
	table.sDesc[0] = ( struct i3MTRRDesc ){ 6, 0, 0x80000800, 15 };
	struct i3MTRRDescrTable old = table;
	if ( reserve_wc( &table, 0xfd000000, 4096000, 36 ) || /* needs six free slots */
	     reserve_wc( &table, 0x7ff00000, 0x200000, 36 ) ||
	     reserve_wc( &table, 0xfffff000, 8192, 36 ) ||
	     reserve_wc( &table, 0xfd000001, 4096, 36 ) ||
	     memcmp( &table, &old, sizeof( table ) ) )
		return 0;
	if ( !reserve_wc( &table, 0xfd000000, 0x300000, 36 ) ||
	     memcmp( &table.sDesc[0], &old.sDesc[0], sizeof( table.sDesc[0] ) ) ||
	     table.sDesc[1].nBaseLow != 0xfd000001 || table.sDesc[1].nMaskLow != 0xffe00800 ||
	     table.sDesc[1].nMaskHigh != 15 || table.sDesc[2].nBaseLow != 0xfd200001 ||
	     table.sDesc[2].nMaskLow != 0xfff00800 || table.sDesc[2].nMaskHigh != 15 )
		return 0;
	table = ( struct i3MTRRDescrTable ){ .nNumDesc = 2 };
	return reserve_wc( &table, 0xffffd000, 12288, 40 ) &&
	       table.sDesc[0].nMaskLow == 0xfffff800 && table.sDesc[0].nMaskHigh == 255 &&
	       table.sDesc[1].nBaseLow == 0xffffe001 && table.sDesc[1].nMaskLow == 0xffffe800;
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

	if ( !check_ranges() )
		return 1;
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
	AreaInfo_s sInfo;
	if ( get_area_info( hArea, &sInfo ) || ( sInfo.nProtection & AREA_WRCOMB ) )
		return 1;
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
	if ( remap_area( hArea, ( void * )0xfffff000u ) >= 0 || errno != EINVAL ||
	     remap_area( hArea, ( void * )( uintptr_t )sMode.fm_nAddress ) ||
	     get_area_info( hArea, &sInfo ) )
		return 1;
	int nWC = sInfo.nProtection & AREA_WRCOMB;
	printf( "framebuffer WC %d\n", !!nWC );
	pRead = NULL;
	hRead = clone_area( "screen clone", ( void ** )&pRead, AREA_READ, AREA_NO_LOCK, hArea );
	if ( hRead < 0 || get_area_info( hRead, &sInfo ) || ( sInfo.nProtection & AREA_WRCOMB ) != nWC ||
	     !access_denied( pRead, 1 ) ||
	     remap_area( hArea, ( void * )( uintptr_t )sMode.fm_nAddress ) >= 0 || errno != EBUSY ||
	     delete_area( hRead ) < 0 )
		return 1;
	/* A fork of a locked device area must retain the PTE, not copy the
	 * device through its physical address. */
	void *pAlias = NULL;
	area_id hAlias = create_area( "screen alias", &pAlias, 4096, AREA_READ | AREA_WRITE, AREA_FULL_LOCK );
	if ( hAlias < 0 || remap_area( hAlias, ( void * )( uintptr_t )sMode.fm_nAddress ) ||
	     get_area_info( hAlias, &sInfo ) || ( sInfo.nProtection & AREA_WRCOMB ) != nWC )
		return 1;
	hChild = fork();
	if ( hChild == 0 )
	{
		*( volatile uint32_t * )pAlias = 0x123456;
		_exit( 0 );
	}
	if ( hChild < 0 || waitpid( hChild, &nStatus, 0 ) != hChild || nStatus ||
	     *( volatile uint32_t * )pScreen != 0x123456 || delete_area( hAlias ) )
		return 1;
	/* The largest advertised mode extends past the boot mapping and
	 * crosses several page directories. Check its last page as well. */
	size_t nLargest = 0;
	for ( i = 0; i < sSizes.fs_nCount; ++i )
	{
		size_t n = ( size_t )sSizes.fs_asSizes[i].fs_nWidth * sSizes.fs_asSizes[i].fs_nHeight * 4;
		if ( n > nLargest )
			nLargest = n;
	}
	pAlias = NULL;
	hAlias = create_area( "last page", &pAlias, 4096, AREA_READ, AREA_NO_LOCK );
	if ( !nLargest || hAlias < 0 ||
	     remap_area( hAlias, ( void * )( ( sMode.fm_nAddress + nLargest - 1 ) & ~4095u ) ) ||
	     get_area_info( hAlias, &sInfo ) || delete_area( hAlias ) )
		return 1;
	printf( "last page WC %d\n", !!( sInfo.nProtection & AREA_WRCOMB ) );
	printf( "framebuffer aliases passed\n" );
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
	pRead = NULL;
	hRead = clone_area( "survivor", ( void ** )&pRead, AREA_READ, AREA_NO_LOCK, hArea );
	if ( hRead < 0 || delete_area( hArea ) || *( volatile uint32_t * )pRead != colour( &sMode, 0, 0, 255 ) ||
	     delete_area( hRead ) || close( nFile ) )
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
