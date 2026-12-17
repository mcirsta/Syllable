/*
 *  The Syllable application server
 *  Driver for a mouse that says where the pointer is (/dev/input/pointer),
 *  as the one of Hyper-V does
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

#include <stdio.h>
#include <fcntl.h>
#include <math.h>
#include <unistd.h>
#include <errno.h>
#include <string.h>

#include <syllable/pointer.h>

#include "inputnode.h"
#include "thread.h"
#include "server.h"
#include "bitmap.h"

#include <appserver/protocol.h>
#include <util/message.h>

using namespace os;

static int g_nDevice = -1;

class PointerDriver : public InputNode
{
public:
	virtual bool Start();
	virtual int GetType() { return ( IN_MOUSE ); }

private:
	static void EventLoopEntry( void *pData );
	void EventLoop();
};

void PointerDriver::EventLoop()
{
	struct pointer_event sLast = {};

	for( ;; )
	{
		struct pointer_event sEvent;
		ssize_t nBytes = read( g_nDevice, &sEvent, sizeof( sEvent ) );

		if( nBytes < 0 && errno == EINTR )
		{
			continue;
		}
		if( nBytes != sizeof( sEvent ) )
		{
			fprintf( stderr, "Pointer driver: failed to read from the device: %s\n", strerror( errno ) );
			return;
		}
		/* first the place, for a click is where the pointer is */
		if( sEvent.pe_nX != sLast.pe_nX || sEvent.pe_nY != sLast.pe_nY )
		{
			SetMousePos( Point( rint( double( sEvent.pe_nX ) * ( g_pcScreenBitmap->m_nWidth - 1 ) / POINTER_MAX ),
					    rint( double( sEvent.pe_nY ) * ( g_pcScreenBitmap->m_nHeight - 1 ) / POINTER_MAX ) ) );
		}
		for( int i = 0; i < 3; ++i )
		{
			if( ( sEvent.pe_nButtons ^ sLast.pe_nButtons ) & ( 1 << i ) )
			{
				Message *pcEvent = new Message( ( sEvent.pe_nButtons & ( 1 << i ) ) ? M_MOUSE_DOWN : M_MOUSE_UP );

				pcEvent->AddInt32( "_button", i + 1 );
				pcEvent->AddInt32( "_buttons", i + 1 );	// To be removed
				EnqueueEvent( pcEvent );
			}
		}
		if( sEvent.pe_nWheel != 0 )
		{
			Message *pcEvent = new Message( M_WHEEL_MOVED );

			pcEvent->AddPoint( "delta_move", Point( 0, -sEvent.pe_nWheel ) );
			EnqueueEvent( pcEvent );
		}
		sLast = sEvent;
	}
}

void PointerDriver::EventLoopEntry( void *pData )
{
	static_cast < PointerDriver * >( pData )->EventLoop();
}

bool PointerDriver::Start()
{
	return ( start_thread( "pointer", 120, EventLoopEntry, this ) == 0 );
}

extern "C" bool init_input_node()
{
	g_nDevice = open( "/dev/input/pointer", O_RDONLY );
	return ( g_nDevice >= 0 );
}

extern "C" int uninit_input_node()
{
	if( g_nDevice >= 0 )
	{
		close( g_nDevice );
	}
	return ( 0 );
}

extern "C" int get_node_count()
{
	return ( 1 );
}

extern "C" InputNode *get_input_node( int nIndex )
{
	return ( nIndex == 0 ? new PointerDriver() : NULL );
}
