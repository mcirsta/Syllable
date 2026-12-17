/* The display driver for /dev/graphics/framebuffer (<syllable/framebuffer.h>):
 * the screen that the boot loader left in a graphics mode, with the sizes that
 * the kernel can give it: the boot loader's, and with QEMU's standard video
 * card others. It has 16 or 32 bits a pixel, and the server's own code
 * (DisplayDriver) draws everything: there is no hardware cursor, overlay or
 * acceleration. The server opens the device and keeps it open; the driver
 * maps the screen, and clears it when the mode is set, as setting a mode does
 * on the other drivers' cards: the server draws only what it changes, on a
 * screen it takes to be black. */

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>

#include <algorithm>

#include <syllable/areas.h>
#include <syllable/framebuffer.h>

#include "ddriver.h"

using namespace os;

class FramebufferDriver : public DisplayDriver
{
public:
	FramebufferDriver( int nFd, const fb_mode & sMode, const fb_sizes & sSizes, color_space eColorSpace );
	~FramebufferDriver();

	area_id Open();
	void Close();

	int GetScreenModeCount();
	bool GetScreenModeDesc( int nIndex, screen_mode * psMode );
	int SetScreenMode( screen_mode sMode );
	screen_mode GetCurrentScreenMode();
	int GetFramebufferOffset();

private:
	int m_nFd;
	fb_mode m_sMode;
	fb_sizes m_sSizes;
	color_space m_eColorSpace;
	area_id m_hArea;
	uint8_t *m_pScreen;
};

FramebufferDriver::FramebufferDriver( int nFd, const fb_mode & sMode, const fb_sizes & sSizes, color_space eColorSpace ):m_nFd( nFd ), m_sMode( sMode ), m_sSizes( sSizes ), m_eColorSpace( eColorSpace )
{
	m_hArea = -1;
	m_pScreen = NULL;
}

FramebufferDriver::~FramebufferDriver()
{
	Close();
}

/* Maps the screen in its largest size, from the page its first pixel is on */
area_id FramebufferDriver::Open()
{
	uint32_t nPage = m_sMode.fm_nAddress & ~( PAGE_SIZE - 1 );
	size_t nSize = ( size_t )m_sMode.fm_nPitch * m_sMode.fm_nHeight;
	void *pAddress = NULL;

	for( uint32_t i = 0; i < m_sSizes.fs_nCount; ++i )
	{
		nSize = std::max( nSize, ( size_t )m_sSizes.fs_asSizes[i].fs_nWidth * m_sSizes.fs_asSizes[i].fs_nHeight * ( m_sMode.fm_nBpp / 8 ) );
	}
	nSize = ( GetFramebufferOffset() + nSize + PAGE_SIZE - 1 ) & ~( size_t )( PAGE_SIZE - 1 );
	m_hArea = create_area( "framebuffer", &pAddress, nSize, AREA_READ | AREA_WRITE | AREA_WRCOMB, AREA_NO_LOCK );
	if( m_hArea < 0 )
	{
		fprintf( stderr, "framebuffer: create_area: %s\n", strerror( errno ) );
		return ( -1 );
	}
	if( remap_area( m_hArea, ( void * )( uintptr_t )nPage ) < 0 )
	{
		fprintf( stderr, "framebuffer: remap_area: %s\n", strerror( errno ) );
		Close();
		return ( -1 );
	}
	m_pScreen = ( uint8_t * )pAddress + GetFramebufferOffset();
	return ( m_hArea );
}

void FramebufferDriver::Close()
{
	if( m_hArea >= 0 )
	{
		delete_area( m_hArea );
		m_hArea = -1;
		m_pScreen = NULL;
	}
}

int FramebufferDriver::GetScreenModeCount()
{
	return ( m_sSizes.fs_nCount );
}

bool FramebufferDriver::GetScreenModeDesc( int nIndex, screen_mode * psMode )
{
	if( nIndex < 0 || ( uint32_t )nIndex >= m_sSizes.fs_nCount )
		return ( false );
	const fb_size & sSize = m_sSizes.fs_asSizes[nIndex];

	*psMode = screen_mode( sSize.fs_nWidth, sSize.fs_nHeight, sSize.fs_nWidth * ( m_sMode.fm_nBpp / 8 ), m_eColorSpace, 60.0f );
	return ( true );
}

int FramebufferDriver::SetScreenMode( screen_mode sMode )
{
	fb_size sSize = { ( uint32_t )sMode.m_nWidth, ( uint32_t )sMode.m_nHeight };

	if( sMode.m_eColorSpace != m_eColorSpace || ioctl( m_nFd, FB_IOCTL_SET_SIZE, &sSize ) < 0 || ioctl( m_nFd, FB_IOCTL_GET_MODE, &m_sMode ) < 0 )
		return ( -1 );
	if( m_pScreen != NULL )
		memset( m_pScreen, 0, ( size_t )m_sMode.fm_nPitch * m_sMode.fm_nHeight );
	return ( 0 );
}

screen_mode FramebufferDriver::GetCurrentScreenMode()
{
	return ( screen_mode( m_sMode.fm_nWidth, m_sMode.fm_nHeight, m_sMode.fm_nPitch, m_eColorSpace, 60.0f ) );
}

int FramebufferDriver::GetFramebufferOffset()
{
	return ( m_sMode.fm_nAddress & ( PAGE_SIZE - 1 ) );
}

/* The colour spaces the server draws in, as the device describes them */
static bool is_mode( const fb_mode & sMode, int nBpp, int nRedPos, int nRedSize, int nGreenPos, int nGreenSize, int nBluePos, int nBlueSize )
{
	return ( sMode.fm_nBpp == nBpp && sMode.fm_nRedPos == nRedPos && sMode.fm_nRedSize == nRedSize && sMode.fm_nGreenPos == nGreenPos && sMode.fm_nGreenSize == nGreenSize && sMode.fm_nBluePos == nBluePos && sMode.fm_nBlueSize == nBlueSize );
}

extern "C" DisplayDriver * init_gfx_driver( int nFd )
{
	fb_mode sMode;
	fb_sizes sSizes;
	color_space eColorSpace;

	if( ioctl( nFd, FB_IOCTL_GET_MODE, &sMode ) < 0 || ioctl( nFd, FB_IOCTL_GET_SIZES, &sSizes ) < 0 )
	{
		fprintf( stderr, "framebuffer: cannot read the mode: %s\n", strerror( errno ) );
		return ( NULL );
	}
	if( is_mode( sMode, 32, 16, 8, 8, 8, 0, 8 ) )
		eColorSpace = CS_RGB32;
	else if( is_mode( sMode, 16, 11, 5, 5, 6, 0, 5 ) )
		eColorSpace = CS_RGB16;
	else
	{
		fprintf( stderr, "framebuffer: %u bits a pixel, red %u+%u, green %u+%u, blue %u+%u: not a mode the server draws in\n", sMode.fm_nBpp, sMode.fm_nRedPos, sMode.fm_nRedSize, sMode.fm_nGreenPos, sMode.fm_nGreenSize, sMode.fm_nBluePos, sMode.fm_nBlueSize );
		return ( NULL );
	}
	fprintf( stderr, "framebuffer: %ux%u, %u bits a pixel, %u sizes\n", sMode.fm_nWidth, sMode.fm_nHeight, sMode.fm_nBpp, sSizes.fs_nCount );
	return ( new FramebufferDriver( nFd, sMode, sSizes, eColorSpace ) );
}
