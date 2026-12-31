/*
 *  The Syllable application server
 *  The screen of Hyper-V: /dev/graphics/hv_video (<syllable/hv_video.h>)
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 */

/*
 * The server draws in the machine's video memory itself; Hyper-V only has
 * to know where. A window is drawn in many small steps, so a thread tells
 * it, at most once in SEND_INTERVAL: what is drawn meanwhile becomes one
 * rectangle. The thread sleeps while nothing is drawn.
 */

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <algorithm>

#include <syllable/areas.h>
#include <syllable/hv_video.h>

#include "ddriver.h"
#include "bitmap.h"

using namespace os;

#define SEND_INTERVAL	5000	/* us; the mouse moves every 8 ms, and each move is to be told at once */

class HyperVDriver : public DisplayDriver
{
public:
	HyperVDriver( int nFd, const hv_video_info & sInfo );
	~HyperVDriver();

	area_id Open();
	void Close();

	int GetScreenModeCount();
	bool GetScreenModeDesc( int nIndex, screen_mode * psMode );
	int SetScreenMode( screen_mode sMode );
	screen_mode GetCurrentScreenMode();

	void BeginGlyphBatch() override;
	void EndGlyphBatch() override;
	void UnlockBitmap( SrvBitmap * pcDstBitmap, SrvBitmap * pcSrcBitmap, IRect cSrcRect, IRect cDstRect );

private:
	void ReportDamage( const IRect &cDstRect );
	static void *SendEntry( void *pData );
	void SendChanges();

	int m_nFd;
	hv_video_info m_sInfo;
	screen_mode m_sScreenMode;
	area_id m_hArea;
	uint8_t *m_pScreen;

	pthread_t m_hThread;
	bool m_bThread;
	pthread_mutex_t m_hLock;	/* for what follows */
	pthread_cond_t m_hChanged;
	bool m_bQuit;
	IRect m_cChanged;		/* not valid when there is nothing to tell */
};

static screen_mode make_mode( const hv_video_mode & sMode )
{
	return ( screen_mode( sMode.hm_nWidth, sMode.hm_nHeight, sMode.hm_nWidth * 4, CS_RGB32, 60.0f ) );
}

HyperVDriver::HyperVDriver( int nFd, const hv_video_info & sInfo ):m_nFd( nFd ), m_sInfo( sInfo ), m_sScreenMode( make_mode( sInfo.hi_asModes[sInfo.hi_nDefault] ) )
{
	m_hArea = -1;
	m_pScreen = NULL;
	m_bThread = false;
	m_bQuit = false;
	pthread_mutex_init( &m_hLock, NULL );
	pthread_cond_init( &m_hChanged, NULL );
}

HyperVDriver::~HyperVDriver()
{
	Close();
	pthread_cond_destroy( &m_hChanged );
	pthread_mutex_destroy( &m_hLock );
}

/* Maps the memory that the largest mode needs */
area_id HyperVDriver::Open()
{
	size_t nSize = 0;
	void *pAddress = NULL;
	int nError;

	for( uint32_t i = 0; i < m_sInfo.hi_nModes; ++i )
		nSize = std::max( nSize, ( size_t )m_sInfo.hi_asModes[i].hm_nWidth * m_sInfo.hi_asModes[i].hm_nHeight * 4 );
	nSize = ( nSize + PAGE_SIZE - 1 ) & ~( size_t )( PAGE_SIZE - 1 );

	m_hArea = create_area( "hv_video", &pAddress, nSize, AREA_READ | AREA_WRITE | AREA_WRCOMB, AREA_NO_LOCK );
	if( m_hArea < 0 )
	{
		fprintf( stderr, "hv_video: create_area: %s\n", strerror( errno ) );
		return ( -1 );
	}
	if( remap_area( m_hArea, ( void * )( uintptr_t )m_sInfo.hi_nAddress ) < 0 )
	{
		fprintf( stderr, "hv_video: remap_area: %s\n", strerror( errno ) );
		Close();
		return ( -1 );
	}
	m_pScreen = ( uint8_t * )pAddress;

	nError = pthread_create( &m_hThread, NULL, SendEntry, this );
	if( nError != 0 )
	{
		fprintf( stderr, "hv_video: pthread_create: %s\n", strerror( nError ) );
		Close();
		return ( -1 );
	}
	m_bThread = true;
	return ( m_hArea );
}

void HyperVDriver::Close()
{
	if( m_bThread )
	{
		pthread_mutex_lock( &m_hLock );
		m_bQuit = true;
		pthread_cond_signal( &m_hChanged );
		pthread_mutex_unlock( &m_hLock );
		pthread_join( m_hThread, NULL );
		m_bThread = false;
	}
	if( m_hArea >= 0 )
	{
		delete_area( m_hArea );
		m_hArea = -1;
		m_pScreen = NULL;
	}
}

int HyperVDriver::GetScreenModeCount()
{
	return ( m_sInfo.hi_nModes );
}

bool HyperVDriver::GetScreenModeDesc( int nIndex, screen_mode * psMode )
{
	if( nIndex < 0 || nIndex >= ( int )m_sInfo.hi_nModes )
		return ( false );
	*psMode = make_mode( m_sInfo.hi_asModes[nIndex] );
	return ( true );
}

int HyperVDriver::SetScreenMode( screen_mode sMode )
{
	hv_video_mode sNewMode;

	if( sMode.m_eColorSpace != CS_RGB32 )
		return ( -1 );
	sNewMode.hm_nWidth = sMode.m_nWidth;
	sNewMode.hm_nHeight = sMode.m_nHeight;
	if( m_pScreen != NULL )
		memset( m_pScreen, 0, std::min( ( size_t )m_sInfo.hi_nSize, ( size_t )m_sScreenMode.m_nBytesPerLine * m_sScreenMode.m_nHeight ) );
	if( ioctl( m_nFd, HV_VIDEO_SET_MODE, &sNewMode ) < 0 )
	{
		fprintf( stderr, "hv_video: cannot set %dx%d: %s\n", sMode.m_nWidth, sMode.m_nHeight, strerror( errno ) );
		return ( -1 );
	}
	m_sScreenMode = make_mode( sNewMode );
	return ( 0 );
}

screen_mode HyperVDriver::GetCurrentScreenMode()
{
	return ( m_sScreenMode );
}

/* Drawing threads share the screen. Only merge the rectangles from
 * this thread, and publish them after the last pixel has been written. */
static thread_local bool g_bDrawingText;
static thread_local IRect g_cTextDamage;

void HyperVDriver::BeginGlyphBatch()
{
	g_cTextDamage = IRect();
	g_bDrawingText = true;
}

void HyperVDriver::EndGlyphBatch()
{
	g_bDrawingText = false;
	if( g_cTextDamage.IsValid() )
		ReportDamage( g_cTextDamage );
}

/* The server has drawn in cDstRect */
void HyperVDriver::UnlockBitmap( SrvBitmap * pcDstBitmap, SrvBitmap * pcSrcBitmap, IRect cSrcRect, IRect cDstRect )
{
	if( pcDstBitmap != g_pcScreenBitmap || cDstRect.IsValid() == false )
		return;

	if( g_bDrawingText )
	{
		if( g_cTextDamage.IsValid() )
			g_cTextDamage |= cDstRect;
		else
			g_cTextDamage = cDstRect;
		return;
	}

	ReportDamage( cDstRect );
}

void HyperVDriver::ReportDamage( const IRect &cDstRect )
{
	pthread_mutex_lock( &m_hLock );
	if( m_cChanged.IsValid() )
		m_cChanged |= cDstRect;
	else
	{
		m_cChanged = cDstRect;
		pthread_cond_signal( &m_hChanged );
	}
	pthread_mutex_unlock( &m_hLock );
}

void *HyperVDriver::SendEntry( void *pData )
{
	( ( HyperVDriver * ) pData )->SendChanges();
	return ( NULL );
}

void HyperVDriver::SendChanges()
{
	pthread_mutex_lock( &m_hLock );
	for( ;; )
	{
		while( m_bQuit == false && m_cChanged.IsValid() == false )
			pthread_cond_wait( &m_hChanged, &m_hLock );
		if( m_bQuit )
			break;

		IRect cRect = m_cChanged;
		hv_video_rect sRect = { cRect.left, cRect.top, cRect.right + 1, cRect.bottom + 1 };

		m_cChanged = IRect();
		pthread_mutex_unlock( &m_hLock );

		bool bAgain = ( ioctl( m_nFd, HV_VIDEO_CHANGED, &sRect ) < 0 && errno == EAGAIN );

		usleep( SEND_INTERVAL );
		pthread_mutex_lock( &m_hLock );
		if( bAgain )	/* the host has not read for a while */
		{
			if( m_cChanged.IsValid() )
				m_cChanged |= cRect;
			else
				m_cChanged = cRect;
		}
	}
	pthread_mutex_unlock( &m_hLock );
}

extern "C" DisplayDriver * init_gfx_driver( int nFd )
{
	hv_video_info sInfo;

	if( ioctl( nFd, HV_VIDEO_GET_INFO, &sInfo ) < 0 )
	{
		fprintf( stderr, "hv_video: cannot read the modes: %s\n", strerror( errno ) );
		return ( NULL );
	}
	fprintf( stderr, "hv_video: %u modes, %ux%u proposed\n", sInfo.hi_nModes, sInfo.hi_asModes[sInfo.hi_nDefault].hm_nWidth, sInfo.hi_asModes[sInfo.hi_nDefault].hm_nHeight );
	return ( new HyperVDriver( nFd, sInfo ) );
}
