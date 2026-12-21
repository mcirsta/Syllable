
/*
 *  The Atheos application server
 *  Copyright (C) 1999 - 2001 Kurt Skauen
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
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 *  2003-11-18 - Damien Danneels <ddanneels@free.fr>
 *   improved protocol detection (based on GPM for linux)
 *
 *  2001-08-11 - Intellimouse mouse-wheel support added by a patch
 *  from Catalin Climov <xxl@climov.com>
 */



#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <errno.h>
#include <string.h>

#include "inputnode.h"
#include "thread.h"

#include <appserver/protocol.h>
#include <util/message.h>

using namespace os;

#define GPM_AUX_SEND_ID    0xF2
#define GPM_AUX_ID_ERROR   -1
#define GPM_AUX_ID_PS2     0
#define GPM_AUX_ID_IMPS2   3
#define GPM_AUX_SET_RES        0xE8	/* Set resolution */
#define GPM_AUX_SET_SCALE11    0xE6	/* Set 1:1 scaling */
#define GPM_AUX_SET_SCALE21    0xE7	/* Set 2:1 scaling */
#define GPM_AUX_GET_SCALE      0xE9	/* Get scaling factor */
#define GPM_AUX_SET_STREAM     0xEA	/* Set stream mode */
#define GPM_AUX_SET_SAMPLE     0xF3	/* Set sample rate */
#define GPM_AUX_ENABLE_DEV     0xF4	/* Enable aux device */
#define GPM_AUX_DISABLE_DEV    0xF5	/* Disable aux device */
#define GPM_AUX_RESET          0xFF	/* Reset aux device */
#define GPM_AUX_ACK            0xFA	/* Command byte ACK. */


// (xxl) The PS/2 protocol (regular PS/2 mice)
#define PS2_PROTOCOL 1
// (xxl) The IMPS/2 protocol (IntelliMouse)
#define IMPS2_PROTOCOL 2
// (xxl) The number of "out of sync"'s needed in order to switch
// the mouse protocol. 2 seems a good default
#define SYNC_THRESHOLD 2

static int g_nSerialDevice = -1;
static int g_nProtocol = PS2_PROTOCOL;

class PS2MouseDriver:public InputNode
{
      public:
	PS2MouseDriver();
	~PS2MouseDriver();

	virtual bool Start();
	virtual int GetType()
	{
		return ( IN_MOUSE );
	}

      private:
	static void EventLoopEntry( void *pData );
	void EventLoop();

	// (xxl) Added vertical and horizontal scroll parameters
	// Currently only the vertical scroll is implemented
	void DispatchEvent( int nDeltaX, int nDeltaY, uint32_t nButtons, int nVScroll, int nHScroll );
	void SwitchToProtocol( int nProto );

	// (xxl) protocol type (PS2_PROTOCOL or IMPS2_PROTOCOL)
	int m_nProtocol;

	// (xxl) the number of bytes in the protocol:
	// 3 for PS/2 and 4 for IMPS/2
	int m_nProtoByteCount;

	// (xxl) "out of sync" countdown
	int m_nSyncCount;
};



//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

PS2MouseDriver::PS2MouseDriver()
{
	/* Switch to the protocol detected by init_input_node() */
	SwitchToProtocol( g_nProtocol );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

PS2MouseDriver::~PS2MouseDriver()
{
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void PS2MouseDriver::DispatchEvent( int nDeltaX, int nDeltaY, uint32_t nButtons, int nVScroll, int nHScroll )
{
	Point cDeltaMove( nDeltaX, nDeltaY );
	static uint32_t nLastButtons = 0;
	uint32_t nButtonFlg;

	nButtonFlg = nButtons ^ nLastButtons;
	nLastButtons = nButtons;

	// first the place, for a click is where the pointer is
	if( nDeltaX != 0 || nDeltaY != 0 ) {
		Message *pcEvent = new Message( M_MOUSE_MOVED );

		pcEvent->AddPoint( "delta_move", cDeltaMove );
		EnqueueEvent( pcEvent );
	}
	if( nButtonFlg != 0 ) {
		Message *pcEvent;

		if( nButtonFlg & 0x01 ) {
			if( nButtons & 0x01 ) {
				pcEvent = new Message( M_MOUSE_DOWN );
			} else {
				pcEvent = new Message( M_MOUSE_UP );
			}
			pcEvent->AddInt32( "_button", 1 );
			pcEvent->AddInt32( "_buttons", 1 );	// To be removed
			EnqueueEvent( pcEvent );
		}
		if( nButtonFlg & 0x02 ) {
			if( nButtons & 0x02 ) {
				pcEvent = new Message( M_MOUSE_DOWN );
			} else {
				pcEvent = new Message( M_MOUSE_UP );
			}
			pcEvent->AddInt32( "_button", 2 );
			pcEvent->AddInt32( "_buttons", 2 );	// To be removed
			EnqueueEvent( pcEvent );
		}
		// (xxl) Middle mouse button
		if( nButtonFlg & 0x04 ) {
			if( nButtons & 0x04 ) {
				pcEvent = new Message( M_MOUSE_DOWN );
			} else {
				pcEvent = new Message( M_MOUSE_UP );
			}
			pcEvent->AddInt32( "_button", 3 );
			pcEvent->AddInt32( "_buttons", 3 );	// To be removed
			EnqueueEvent( pcEvent );
		}
	}
	// (xxl) Vertical and/or horizontal scroll
	if( nVScroll != 0 || nHScroll != 0 ) {
		Point cScroll( nHScroll, nVScroll );

		// send a specific scroll message: M_MOUSE_SCROLL
		Message *pcEvent = new Message( M_WHEEL_MOVED );

		// the "delta_move" key contains the scroll amount
		// as a os::Point structure ("x" for horizontal and
		// "y" for vertical). Usually the scroll amount is
		// either -1, 0 or 1, but I noticed that sometimes
		// the mouse send other values as well (-2 and 2 are
		// the most common).
		pcEvent->AddPoint( "delta_move", cScroll );
		EnqueueEvent( pcEvent );
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void PS2MouseDriver::EventLoop()
{
	uint8_t anBuf[4];
	int nIndex = 0;

	for( ;; ) {
		uint8_t nByte;
		int nBytes = read( g_nSerialDevice, &nByte, 1 );

		if( nBytes < 0 && errno == EINTR ) {
			continue;
		}
		if( nBytes != 1 ) {
			fprintf( stderr, "PS2 mouse driver: failed to read from the device: %s\n", strerror( errno ) );
			return;
		}

		if( nIndex == 0 ) {
			// (xxl) The driver chokes on this test if you enable the
			// middle mouse button.
			//if ( (nByte & 0x08) == 0 || (nByte & 0x04) != 0 ) {
			if( ( nByte & 0x08 ) == 0 ) {
				// (xxl) try to switch the mouse protocol on every
				// SYNC_THRESHOLD "out of sync"'s
				// not very smart, but good enough
				m_nSyncCount--;
				if( m_nSyncCount == 0 ) {
					int nProto = PS2_PROTOCOL + IMPS2_PROTOCOL - m_nProtocol;

					fprintf( stderr, "Mouse out of sync. Switching protocol to: %d\n", nProto );
					SwitchToProtocol( nProto );
				}
				continue;	// Out of sync.
			}
		}
		anBuf[nIndex++] = nByte;
		// (xxl) The IntelliMouse uses a 4-byte protocol, as opposite to the
		// regular ps2 mouse, which uses 3-byte.
		// the 4th byte contains scroll information
		// please note that this driver is (yet) incompatible with the
		// regular ps2 mice - I plan to add some sort of autodection ASAP
		// and make it work with both ps2 and imps2 (IntelliMouse)
		if( nIndex >= m_nProtoByteCount ) {
			int x = anBuf[1];
			int y = anBuf[2];
			int nVScroll = 0;

			// the sign of a move is its ninth bit, in the first byte
			if( anBuf[0] & 0x10 ) {
				x -= 256;
			}
			if( anBuf[0] & 0x20 ) {
				y -= 256;
			}
			uint32_t nButtons = 0;

			if( anBuf[0] & 0x01 ) {
				nButtons |= 0x01;
			}
			if( anBuf[0] & 0x02 ) {
				nButtons |= 0x02;
			}
			// (xxl) check the middle button
			if( anBuf[0] & 0x04 ) {
				nButtons |= 0x04;
			}
			if( m_nProtoByteCount > 3 ) {
				// (xxl) scroll wheel - vertical
				nVScroll = static_cast < int8_t > ( anBuf[3] );
			}
			DispatchEvent( x, -y, nButtons, nVScroll, 0 );
			nIndex = 0;
		}
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void PS2MouseDriver::EventLoopEntry( void *pData )
{
	static_cast < PS2MouseDriver * >( pData )->EventLoop();
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

bool PS2MouseDriver::Start()
{
	return ( start_thread( "ps2_mouse", 120, EventLoopEntry, this ) == 0 );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void PS2MouseDriver::SwitchToProtocol( int nProto )
{
	m_nSyncCount = SYNC_THRESHOLD;
	switch ( nProto ) {
	case PS2_PROTOCOL:
		m_nProtocol = nProto;
		m_nProtoByteCount = 3;
		break;
	case IMPS2_PROTOCOL:
		m_nProtocol = nProto;
		m_nProtoByteCount = 4;
		break;
	default:
		fprintf( stderr, "Unknown mouse protocol requested: %d\n", nProto );
		break;
	}
}



/*
 * Sends one byte to the ps2-type mouse.
 * Returns true if the mouse acknowledged it.
 */
static bool send_to_mouse( int fd, unsigned char nByte )
{
	unsigned char nAnswer;

	return ( write( fd, &nByte, 1 ) == 1 && read( fd, &nAnswer, 1 ) == 1 && nAnswer == GPM_AUX_ACK );
}

/*
 * Sends the SEND_ID command to the ps2-type mouse.
 * Return one of GPM_AUX_ID_...
 */
static int read_mouse_id( int fd )
{
	unsigned char id;

	if( send_to_mouse( fd, GPM_AUX_SEND_ID ) == false || read( fd, &id, 1 ) != 1 ) {
		return ( GPM_AUX_ID_ERROR );
	}

	return ( id );
}

/**
 * Writes the given data to the ps2-type mouse.
 * Checks for an ACK from each byte.
 * 
 * Returns 0 if OK, or >0 if 1 or more errors occurred.
 */
static int write_to_mouse( int fd, unsigned char *data, size_t len )
{
	size_t i;
	int error = 0;

	for( i = 0; i < len; i++ ) {
		if( send_to_mouse( fd, data[i] ) == false )
			error++;
	}

	/* flush any left-over input */
	usleep( 30000 );
	tcflush( fd, TCIFLUSH );
	return ( error );
}


//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

static bool init_mouse()
{
	int id;
	static unsigned char basic_init[] = { GPM_AUX_ENABLE_DEV, GPM_AUX_SET_SAMPLE, 100 };
	static unsigned char imps2_init[] = { GPM_AUX_SET_SAMPLE, 200, GPM_AUX_SET_SAMPLE, 100, GPM_AUX_SET_SAMPLE, 80, };
	static unsigned char ps2_init[] = { GPM_AUX_SET_SCALE11, GPM_AUX_ENABLE_DEV, GPM_AUX_SET_SAMPLE, 100, GPM_AUX_SET_RES, 3, };
	static unsigned char enable[] = { GPM_AUX_ENABLE_DEV, };

	/* Do a basic init in case the mouse is confused */
	write_to_mouse( g_nSerialDevice, basic_init, sizeof( basic_init ) );

	/* Now try again and make sure we have a PS/2 mouse */
	if( write_to_mouse( g_nSerialDevice, basic_init, sizeof( basic_init ) ) != 0 ) {
		fprintf( stderr, "PS2 mouse init failed !\n" );
		return ( false );
	}

	/* Try to switch to 3 button mode */
	if( write_to_mouse( g_nSerialDevice, imps2_init, sizeof( imps2_init ) ) != 0 ) {
		fprintf( stderr, "Switch to 3 button mode failed !\n" );
		return ( false );
	}

	/* Read the mouse id */
	id = read_mouse_id( g_nSerialDevice );
	if( id == GPM_AUX_ID_ERROR ) {
		fprintf( stderr, "Read mouse id failed !\n" );
		id = GPM_AUX_ID_PS2;
	}

	/* And do the real initialisation */
	if( write_to_mouse( g_nSerialDevice, ps2_init, sizeof( ps2_init ) ) != 0 ) {
		fprintf( stderr, "PS2 mouse real init failed !\n" );
	}

	if( id == GPM_AUX_ID_IMPS2 ) {
		/* Really an intellipoint, so initialise 3 button mode (4 byte packets) */
		fprintf( stderr, "IMPS2 mouse detected.\n" );
		g_nProtocol = IMPS2_PROTOCOL;
	} else {
		if( id != GPM_AUX_ID_PS2 ) {
			fprintf( stderr, "PS2 mouse detected with unknown id (%d).\n", id );
		} else {
			fprintf( stderr, "PS2 mouse detected.\n" );
		}
	}
	if( write_to_mouse( g_nSerialDevice, enable, sizeof( enable ) ) != 0 ) {
		fprintf( stderr, "PS2 mouse: enabling failed !\n" );
		return ( false );
	}
	return ( true );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

extern "C" bool init_input_node()
{
	g_nSerialDevice = open( "/dev/misc/ps2aux", O_RDWR );
	if( g_nSerialDevice < 0 ) {
		fprintf( stderr, "No PS2 pointing device found\n" );
		return ( false );
	}
	if( init_mouse() == false ) {
		close( g_nSerialDevice );
		g_nSerialDevice = -1;
		return ( false );
	}
	return ( true );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

extern "C" int uninit_input_node()
{
	if( g_nSerialDevice >= 0 ) {
		close( g_nSerialDevice );
	}
	return ( 0 );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

extern "C" int get_node_count()
{
	return ( 1 );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

extern "C" InputNode * get_input_node( int nIndex )
{
	if( nIndex != 0 ) {
		fprintf( stderr, "PS2 mouse driver: get_input_node() called with invalid index %d\n", nIndex );
		return ( NULL );
	}
	return ( new PS2MouseDriver() );
}
