/*
 *  The Syllable application server
 *  USB keyboard appserver driver
 *  Copyright (C) 1999 - 2001 Kurt Skauen
 *  Copyright (C) 2005 - 2006 Arno Klenke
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
#include "keyboard.h"
#include "thread.h"

#include <appserver/protocol.h>
#include <util/message.h>

using namespace os;

static int g_nDevice = -1;

class USBKeyboardDriver : public InputNode
{
public:
    USBKeyboardDriver();
    ~USBKeyboardDriver();

    virtual bool Start();
    virtual int  GetType() { return( IN_KEYBOARD ); }
private:
	void SetLED( int nKeyCode );
    static void EventLoopEntry( void* pData );
    void EventLoop();
    void DispatchEvent( int nKeyCode );
};



//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

USBKeyboardDriver::USBKeyboardDriver()
{
	/* TODO: LEDS */
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

USBKeyboardDriver::~USBKeyboardDriver()
{
}


void USBKeyboardDriver::SetLED( int nKeyCode )
{
	/* TODO: */
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void USBKeyboardDriver::DispatchEvent( int nKeyCode )
{
	SetLED( nKeyCode );
	Message* pcEvent = new Message( nKeyCode & 0x80 ? M_KEY_UP : M_KEY_DOWN );
	pcEvent->AddInt32( "_key", nKeyCode );
	EnqueueEvent( pcEvent );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void USBKeyboardDriver::EventLoop()
{
	uint8_t anKeyCodes[16];

	for( ;; )
	{
		int nBytes = read( g_nDevice, anKeyCodes, sizeof( anKeyCodes ) );

		if( nBytes < 0 && errno == EINTR )
		{
			continue;
		}
		if( nBytes <= 0 )
		{
			fprintf( stderr, "USB keyboard driver: failed to read from the device: %s\n", strerror( errno ) );
			return;
		}
		for( int i = 0; i < nBytes; ++i )
		{
			if( anKeyCodes[i] != 0 )
			{
				DispatchEvent( anKeyCodes[i] );
			}
		}
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void USBKeyboardDriver::EventLoopEntry( void* pData )
{
    static_cast < USBKeyboardDriver* >( pData )->EventLoop();
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

bool USBKeyboardDriver::Start()
{
    return( start_thread( "usb_keyboard", 120, EventLoopEntry, this ) == 0 );
}


//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

extern "C" bool init_input_node()
{
	g_nDevice = open( "/dev/input/usb_keyboard", O_RDONLY );
	if( g_nDevice < 0 )
	{
		fprintf( stderr, "No USB keyboard found\n" );
		return( false );
	}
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
	close( g_nDevice );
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
	fprintf( stderr, "Keyboard driver: get_input_node() called with invalid index %d\n", nIndex );
	return( NULL );
    }
    return( new USBKeyboardDriver() );
}
