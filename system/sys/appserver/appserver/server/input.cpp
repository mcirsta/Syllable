
/*
 *  The AtheOS application server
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
 */

#include <stdio.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>


#include "monotonic_time.h"
#include "thread.h"
#include "inputnode.h"
#include "server.h"
#include "layer.h"
#include "swindow.h"
#include "keyboard.h"
#include "bitmap.h"
#include "config.h"

#include <util/message.h>

using namespace os;

MessageQueue InputNode::s_cEventQueue;
Point InputNode::s_cMousePos( 0, 0 );
uint32_t InputNode::s_nMouseButtons = 0;
std::atomic<int> InputNode::s_nMouseMoveEventCount( 0 );

/* Guards the event queue and the state of the mouse. The condition is
 * signalled for each event that goes into the queue; its waits are timed by
 * monotonic_time()'s clock. */
static struct EventLock
{
	EventLock()
	{
		pthread_condattr_t sAttr;

		pthread_condattr_init( &sAttr );
		pthread_condattr_setclock( &sAttr, CLOCK_MONOTONIC );
		pthread_cond_init( &m_hCond, &sAttr );
		pthread_condattr_destroy( &sAttr );
	}
	pthread_mutex_t m_hMutex = PTHREAD_MUTEX_INITIALIZER;
	pthread_cond_t m_hCond;
} g_cEventLock;

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void InputNode :: _CalculateMouseMovement( Point& cDeltaMove )
{
	cDeltaMove.x = cDeltaMove.x * AppserverConfig::GetInstance()->GetMouseSpeed();
	cDeltaMove.y = cDeltaMove.y * AppserverConfig::GetInstance()->GetMouseSpeed();

	double acceleration = 1;
	acceleration = 1 + sqrt( cDeltaMove.x * cDeltaMove.x + cDeltaMove.y * cDeltaMove.y ) * AppserverConfig::GetInstance()->GetMouseAcceleration();
	
	if( cDeltaMove.x > 0 )
		cDeltaMove.x = floor( cDeltaMove.x * acceleration );
	else
		cDeltaMove.x = ceil( cDeltaMove.x * acceleration );
	if( cDeltaMove.y > 0 )
		cDeltaMove.y = floor( cDeltaMove.y * acceleration );
	else
		cDeltaMove.y = ceil( cDeltaMove.y * acceleration );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

InputNode::InputNode()
{
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

InputNode::~InputNode()
{
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void InputNode::SetMousePos( const Point & cPos )
{
//    if ( cPos != s_cMousePos ) {
	Message *pcEvent = new Message( M_MOUSE_MOVED );

	pcEvent->AddPoint( "position", cPos );
	EnqueueEvent( pcEvent );
//    }
}

/* Reports the pointer where it is, for the windows that have changed below it.
 * A move by nothing: SetMousePos() with what GetMousePos() gave would undo a
 * move that the mouse has made since. */
void InputNode::RepeatMousePos()
{
	Message *pcEvent = new Message( M_MOUSE_MOVED );

	pcEvent->AddPoint( "delta_move", Point( 0, 0 ) );
	EnqueueEvent( pcEvent );
}

Point InputNode::GetMousePos()
{
	return ( s_cMousePos );
}

uint32_t InputNode::GetMouseButtons()
{
	return ( s_nMouseButtons );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void InputNode::EnqueueEvent( Message * pcEvent )
{
	int32_t nButton = 0;

	pthread_mutex_lock( &g_cEventLock.m_hMutex );

	pcEvent->AddInt32( "_qualifiers", GetQualifiers() );
	pcEvent->AddInt64( "_timestamp", monotonic_time() );

	switch ( pcEvent->GetCode() )
	{
	case M_MOUSE_DOWN:
		if( pcEvent->FindInt32( "_button", &nButton ) == 0 )
		{
			if( AppserverConfig::GetInstance()->GetMouseSwapButtons() && (nButton == 1 || nButton == 2) )
			{
				/* Swap buttons 1 & 2 */
				nButton = 3 - nButton;
				pcEvent->RemoveName( "_button" );
				pcEvent->AddInt32( "_button", nButton );
			}
			s_nMouseButtons |= 1 << ( nButton - 1 );
		}
		break;
	case M_MOUSE_UP:
		if( pcEvent->FindInt32( "_button", &nButton ) == 0 )
		{
			if( AppserverConfig::GetInstance()->GetMouseSwapButtons() && (nButton == 1 || nButton == 2) )
			{
				/* Swap buttons 1 & 2 */
				nButton = 3 - nButton;
				pcEvent->RemoveName( "_button" );
				pcEvent->AddInt32( "_button", nButton );
			}
			s_nMouseButtons &= ~( 1 << ( nButton - 1 ) );
		}
		break;
	case M_MOUSE_MOVED:
		{
			Point cDeltaMove;
			Point cPos;

			if( pcEvent->FindPoint( "position", &cPos ) == 0 )
			{
				/* a place on the screen, where the speed has no part */
				s_cMousePos = cPos;
			}
			else if( pcEvent->FindPoint( "delta_move", &cDeltaMove ) == 0 )
			{
				_CalculateMouseMovement( cDeltaMove );
				s_cMousePos += cDeltaMove;
			}
			else
			{
				fprintf( stderr, "InputNode::EnqueueEvent() M_MOUSE_MOVED event without position and delta_move\n" );
			}
			pcEvent->AddInt32( "_button", s_nMouseButtons );	// To be removed
			pcEvent->AddInt32( "_buttons", s_nMouseButtons );
			s_nMouseMoveEventCount++;
			break;
		}
    }
	if( s_cMousePos.x < 0 )
		s_cMousePos.x = 0;
	if( s_cMousePos.x >= g_pcScreenBitmap->m_nWidth )
		s_cMousePos.x = g_pcScreenBitmap->m_nWidth - 1;
	if( s_cMousePos.y < 0 )
		s_cMousePos.y = 0;
	if( s_cMousePos.y >= g_pcScreenBitmap->m_nHeight )
		s_cMousePos.y = g_pcScreenBitmap->m_nHeight - 1;


	pcEvent->AddPoint( "_scr_pos", s_cMousePos );

	s_cEventQueue.AddMessage( pcEvent );
	pthread_cond_signal( &g_cEventLock.m_hCond );
	pthread_mutex_unlock( &g_cEventLock.m_hMutex );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
//	Waits for the next event, until nTimeOut (monotonic_time()) at most if
//	that is not 0. Returns NULL when that time has come.
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

Message *InputNode::WaitForEvent( bigtime_t nTimeOut )
{
	Message *pcEvent;
	int nError = 0;

	pthread_mutex_lock( &g_cEventLock.m_hMutex );
	while( ( pcEvent = s_cEventQueue.NextMessage() ) == NULL && nError != ETIMEDOUT )
	{
		if( nTimeOut == 0 )
		{
			pthread_cond_wait( &g_cEventLock.m_hCond, &g_cEventLock.m_hMutex );
		}
		else
		{
			struct timespec sTime;

			sTime.tv_sec = nTimeOut / 1000000;
			sTime.tv_nsec = ( nTimeOut % 1000000 ) * 1000;
			nError = pthread_cond_timedwait( &g_cEventLock.m_hCond, &g_cEventLock.m_hMutex, &sTime );
		}
	}
	pthread_mutex_unlock( &g_cEventLock.m_hMutex );
	return ( pcEvent );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void InputNode::EventLoop()
{
	bigtime_t nRepeatTime = 0;	/* when the key that is held comes again, or 0 */

	for( ;; )
	{
		Message *pcEvent = WaitForEvent( nRepeatTime );

		if( pcEvent == NULL )
		{
			nRepeatTime = HandleKeyboard( false, 0 );
			continue;
		}
		if( pcEvent->GetCode() == M_MOUSE_MOVED )
		{
			/* only the last of the moves that wait is shown */
			if( --s_nMouseMoveEventCount != 0 )
			{
				delete pcEvent;

				continue;
			}
			g_cLayerGate.Close();
			g_pcDispDrv->SetMousePos( static_cast < IPoint > ( s_cMousePos ) );
			g_cLayerGate.Open();
		}
		if( pcEvent->GetCode() == M_KEY_DOWN || pcEvent->GetCode() == M_KEY_UP )
		{
			int nKeyCode = 0;

			pcEvent->FindInt32( "_key", &nKeyCode );
			nRepeatTime = HandleKeyboard( true, nKeyCode );
		}
		else
		{
			AppServer::GetInstance()->ResetEventTime(  );
			SrvWindow::HandleInputEvent( pcEvent );
		}
		delete pcEvent;
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void InputNode::EventLoopEntry( void *pData )
{
	EventLoop();
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void InitInputSystem()
{
	char zInputDrvPath[1024] = "/usr/lib/appserver/input/";
	int nPathLen = strlen( zInputDrvPath );
	DIR *pDir = opendir( zInputDrvPath );
	bool bMouseFound = false;

	if( pDir != NULL )
	{
		struct dirent *psEntry;

		while( ( psEntry = readdir( pDir ) ) != NULL )
		{
			if( strcmp( psEntry->d_name, "." ) == 0 || strcmp( psEntry->d_name, ".." ) == 0 )
			{
				continue;
			}
			fprintf( stderr, "Probe input node %s\n", psEntry->d_name );
			zInputDrvPath[nPathLen] = '\0';
			strcat( zInputDrvPath, psEntry->d_name );
			void *pLib = dlopen( zInputDrvPath, RTLD_NOW );

			if( pLib == NULL )
			{
				fprintf( stderr, "failed to load input node %s: %s\n", zInputDrvPath, dlerror() );
				continue;
			}
			in_init *pInitFunc;
			in_get_node_count *pGetNodeCount;
			in_get_input_node *pGetInputNode;

			pInitFunc = ( in_init * )dlsym( pLib, "init_input_node" );
			if( pInitFunc == NULL )
			{
				fprintf( stderr, "Input node %s does not export entry point init_input_node()\n", psEntry->d_name );
				dlclose( pLib );
				continue;
			}
			pGetNodeCount = ( in_get_node_count * )dlsym( pLib, "get_node_count" );
			if( pGetNodeCount == NULL )
			{
				fprintf( stderr, "Input node %s does not export entry point get_node_count()\n", psEntry->d_name );
				dlclose( pLib );
				continue;
			}
			pGetInputNode = ( in_get_input_node * )dlsym( pLib, "get_input_node" );
			if( pGetInputNode == NULL )
			{
				fprintf( stderr, "Input node %s does not export entry point get_input_node()\n", psEntry->d_name );
				dlclose( pLib );
				continue;
			}

			if( pInitFunc() == false )
			{
				fprintf( stderr, "Input node %s failed to initialize\n", psEntry->d_name );
				dlclose( pLib );
				continue;
			}
			int nCount = pGetNodeCount();

			for( int i = 0; i < nCount; ++i )
			{
				InputNode *pcNode = pGetInputNode( i );

				if( pcNode != NULL )
				{
					if( pcNode->Start() )
					{
						if( pcNode->GetType() == InputNode::IN_MOUSE )
						{
							bMouseFound = true;
						}
					}
				}
			}
		}
	}
	else
	{
		fprintf( stderr, "Error: failed to open input driver directory\n" );
	}

	if( bMouseFound == false )
	{
		fprintf( stderr, "No mouse input node found!\n" );
	}

	start_thread( "input_thread", DISPLAY_PRIORITY, InputNode::EventLoopEntry, NULL );
}
