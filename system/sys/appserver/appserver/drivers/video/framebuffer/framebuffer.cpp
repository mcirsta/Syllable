/* The display driver for /dev/graphics/framebuffer (<syllable/framebuffer.h>):
 * the screen that the boot loader left in a graphics mode, as it is. It has
 * one mode, which cannot be changed, of 16 or 32 bits a pixel, and the
 * server's own code (DisplayDriver) draws everything: there is no hardware
 * cursor, overlay or acceleration. The server opens the device and keeps it
 * open; the driver maps the screen, and clears it when the mode is set, as
 * setting a mode does on the other drivers' cards: the server draws only
 * what it changes, on a screen it takes to be black. */

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>

#include <syllable/areas.h>
#include <syllable/framebuffer.h>

#include "ddriver.h"

using namespace os;

class FramebufferDriver : public DisplayDriver
{
public:
	FramebufferDriver( const fb_mode & sMode, color_space eColorSpace );
	~FramebufferDriver();

	area_id Open();
	void Close();

	int GetScreenModeCount();
	bool GetScreenModeDesc( int nIndex, screen_mode * psMode );
	int SetScreenMode( screen_mode sMode );
	screen_mode GetCurrentScreenMode();
	int GetFramebufferOffset();

private:
	fb_mode m_sMode;
	screen_mode m_sScreenMode;
	area_id m_hArea;
	uint8_t *m_pScreen;
};

FramebufferDriver::FramebufferDriver( const fb_mode & sMode, color_space eColorSpace ):m_sMode( sMode ), m_sScreenMode( sMode.fm_nWidth, sMode.fm_nHeight, sMode.fm_nPitch, eColorSpace, 60.0f )
{
	m_hArea = -1;
	m_pScreen = NULL;
}

FramebufferDriver::~FramebufferDriver()
{
	Close();
}

/* Maps the screen, from the page its first pixel is on */
area_id FramebufferDriver::Open()
{
	uint32_t nPage = m_sMode.fm_nAddress & ~( PAGE_SIZE - 1 );
	size_t nSize = ( GetFramebufferOffset() + ( size_t )m_sMode.fm_nPitch * m_sMode.fm_nHeight + PAGE_SIZE - 1 ) & ~( size_t )( PAGE_SIZE - 1 );
	void *pAddress = NULL;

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
	return ( 1 );
}

bool FramebufferDriver::GetScreenModeDesc( int nIndex, screen_mode * psMode )
{
	if( nIndex != 0 )
		return ( false );
	*psMode = m_sScreenMode;
	return ( true );
}

/* Only the mode there is */
int FramebufferDriver::SetScreenMode( screen_mode sMode )
{
	if( sMode.m_nWidth != m_sScreenMode.m_nWidth || sMode.m_nHeight != m_sScreenMode.m_nHeight || sMode.m_eColorSpace != m_sScreenMode.m_eColorSpace )
		return ( -1 );
	if( m_pScreen != NULL )
		memset( m_pScreen, 0, ( size_t )m_sMode.fm_nPitch * m_sMode.fm_nHeight );
	return ( 0 );
}

screen_mode FramebufferDriver::GetCurrentScreenMode()
{
	return ( m_sScreenMode );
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
	color_space eColorSpace;

	if( ioctl( nFd, FB_IOCTL_GET_MODE, &sMode ) < 0 )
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
	fprintf( stderr, "framebuffer: %ux%u, %u bits a pixel\n", sMode.fm_nWidth, sMode.fm_nHeight, sMode.fm_nBpp );
	return ( new FramebufferDriver( sMode, eColorSpace ) );
}
