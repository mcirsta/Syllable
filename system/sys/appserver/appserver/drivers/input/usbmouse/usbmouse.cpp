/*
 *  The Syllable application server
 *	USB mouse appserver driver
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
 */


 
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>

#include "inputnode.h"
#include "thread.h"

#include <appserver/protocol.h>
#include <util/message.h>

using namespace os;

static int g_nSerialDevice = -1;

class USBMouseDriver : public InputNode
{
public:
    USBMouseDriver();
    ~USBMouseDriver();

    virtual bool Start();
    virtual int  GetType() { return( IN_MOUSE ); }
  
private:
    static void EventLoopEntry( void* pData );
    void EventLoop();
    // (xxl) Added vertical and horizontal scroll parameters
    // Currently only the vertical scroll is implemented
    void DispatchEvent( int nDeltaX, int nDeltaY, uint32_t nButtons, int nVScroll, int nHScroll );
};



//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

USBMouseDriver::USBMouseDriver()
{
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

USBMouseDriver::~USBMouseDriver()
{
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void USBMouseDriver::DispatchEvent( int nDeltaX, int nDeltaY, uint32_t nButtons, int nVScroll, int nHScroll )
{
    Point cDeltaMove( nDeltaX, nDeltaY );
    static uint32_t nLastButtons = 0;
    uint32_t 	nButtonFlg;
  
    nButtonFlg	= nButtons ^ nLastButtons;
    nLastButtons	= nButtons;

    // first the place, for a click is where the pointer is
    if ( nDeltaX != 0 || nDeltaY != 0 ) {
	Message* pcEvent = new Message( M_MOUSE_MOVED );
	pcEvent->AddPoint( "delta_move", cDeltaMove );
	EnqueueEvent( pcEvent );
    }
    if ( nButtonFlg != 0 ) {
	Message* pcEvent;
    
	if ( nButtonFlg & 0x01 ) {
	    if ( nButtons & 0x01 ) {
		pcEvent = new Message( M_MOUSE_DOWN );
	    } else {
		pcEvent = new Message( M_MOUSE_UP );
	    }
	    pcEvent->AddInt32( "_button", 1 );
	    pcEvent->AddInt32( "_buttons", 1 ); // To be removed
	    EnqueueEvent( pcEvent );
	}
	if ( nButtonFlg & 0x02 ) {
	    if ( nButtons & 0x02 ) {
		pcEvent = new Message( M_MOUSE_DOWN );
	    } else {
		pcEvent = new Message( M_MOUSE_UP );
	    }
	    pcEvent->AddInt32( "_button", 2 );
	    pcEvent->AddInt32( "_buttons", 2 ); // To be removed
	    EnqueueEvent( pcEvent );
	}
        // (xxl) Middle mouse button
	if ( nButtonFlg & 0x04 ) {
	    if ( nButtons & 0x04 ) {
		pcEvent = new Message( M_MOUSE_DOWN );
	    } else {
		pcEvent = new Message( M_MOUSE_UP );
	    }
	    pcEvent->AddInt32( "_button", 3 );
	    pcEvent->AddInt32( "_buttons", 3 ); // To be removed
	    EnqueueEvent( pcEvent );
	}
    }
    // (xxl) Vertical and/or horizontal scroll
    if( nVScroll !=0 || nHScroll != 0 ) {
       Point cScroll( nHScroll, nVScroll );
       // send a specific scroll message: M_MOUSE_SCROLL
       Message* pcEvent = new Message( M_WHEEL_MOVED );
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

void USBMouseDriver::EventLoop()
{
    int8_t anBuf[4];
    uint32_t nButtons = 0;
  
    for (;;)
    {
	int nBytes = read( g_nSerialDevice, anBuf, 4 );

	if ( nBytes < 0 && errno == EINTR ) {
	    continue;
	}
	if ( nBytes != 4 ) {
	    fprintf( stderr, "USB mouse driver: failed to read from the device: %s\n", strerror( errno ) );
	    return;
	}
	    int x = (int)((float)anBuf[1] * 1.5);
	    int y = (int)((float)anBuf[2] * 1.5);
	    int nVScroll = 0;
	    
	    nButtons = 0;
	    if ( anBuf[0] & 0x01 ) {
		nButtons |= 0x01;
	    }
	    if ( anBuf[0] & 0x02 ) {
		nButtons |= 0x02;
	    }
	      // (xxl) check the middle button
	    if ( anBuf[0] & 0x04 ) {
	        nButtons |= 0x04;
	    }
	   
		nVScroll = anBuf[3];
	    DispatchEvent( x, y, nButtons, -nVScroll, 0 );
    }
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void USBMouseDriver::EventLoopEntry( void* pData )
{
    static_cast < USBMouseDriver* >( pData )->EventLoop();
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

bool USBMouseDriver::Start()
{
    return( start_thread( "usb_mouse", 120, EventLoopEntry, this ) == 0 );
}


//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

extern "C" bool init_input_node()
{
    g_nSerialDevice = open( "/dev/input/usb_mouse", O_RDWR );
    if ( g_nSerialDevice < 0 ) {
	fprintf( stderr, "No USB mouse device node found\n" );
	return( false );
    }
    fprintf( stderr, "Found USB mouse device node\n" );
   
    
    return( true );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

extern "C" int uninit_input_node()
{
    if ( g_nSerialDevice >= 0 ) {
	close( g_nSerialDevice );
    }
    return( 0 );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

extern "C" int get_node_count()
{
    return( 1 );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

extern "C" InputNode* get_input_node( int nIndex )
{
    if ( nIndex != 0 ) {
	fprintf( stderr, "USB mouse driver: get_input_node() called with invalid index %d\n", nIndex );
	return( NULL );
    }
    return( new USBMouseDriver() );
}
